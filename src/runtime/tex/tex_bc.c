/* CerezaPC BC1..BC7 Software Texture Decoding & Encoding Engine
 * Pure C11/POSIX implementation.
 * Budget: <= 450 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tex_decode.h"
#include "tex_internal.h"

int tex_bc7_p56_anchor = 6;

static inline uint32_t br_get(const uint8_t *p, int *pos, int n) {
    uint32_t v = bits128(p, *pos, n);
    *pos += n;
    return v;
}

static inline uint32_t br_get_rev(const uint8_t *p, int *pos, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++, (*pos)++) {
        v |= (uint32_t)((p[*pos >> 3] >> (*pos & 7)) & 1) << (n - 1 - i);
    }
    return v;
}

/* BC1 colour block (8 bytes) into out[4][4] RGBA8 */
void bc1_block(const uint8_t *b, uint8_t *out, int pitch, int four_colors, int alpha0) {
    uint32_t c0 = (uint32_t)b[0] | ((uint32_t)b[1] << 8);
    uint32_t c1 = (uint32_t)b[2] | ((uint32_t)b[3] << 8);
    uint32_t idx = rd32le(b + 4);
    uint8_t pal[4][4];

    pal[0][0] = (uint8_t)(((c0 >> 11) << 3) | (c0 >> 13));
    pal[0][1] = (uint8_t)((((c0 >> 5) & 63) << 2) | ((c0 >> 9) & 3));
    pal[0][2] = (uint8_t)(((c0 & 31) << 3) | ((c0 >> 2) & 7));
    pal[0][3] = 255;

    pal[1][0] = (uint8_t)(((c1 >> 11) << 3) | (c1 >> 13));
    pal[1][1] = (uint8_t)((((c1 >> 5) & 63) << 2) | ((c1 >> 9) & 3));
    pal[1][2] = (uint8_t)(((c1 & 31) << 3) | ((c1 >> 2) & 7));
    pal[1][3] = 255;

    if (four_colors || c0 > c1) {
        for (int i = 0; i < 3; i++) {
            pal[2][i] = (uint8_t)((2 * pal[0][i] + pal[1][i] + 1) / 3);
            pal[3][i] = (uint8_t)((pal[0][i] + 2 * pal[1][i] + 1) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int i = 0; i < 3; i++) {
            pal[2][i] = (uint8_t)((pal[0][i] + pal[1][i]) / 2);
            pal[3][i] = 0;
        }
        pal[2][3] = 255;
        pal[3][3] = alpha0 ? 0 : 255;
    }
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++, idx >>= 2) {
            memcpy(out + y * pitch + x * 4, pal[idx & 3], 4);
        }
    }
}

/* BC4 channel block (8 bytes) -> 16 values */
void bc4_block(const uint8_t *b, int *out, int snorm) {
    int a0 = b[0], a1 = b[1], pal[8];
    uint64_t idx = rd64le(b) >> 16;
    if (snorm) {
        a0 = (int8_t)b[0]; a1 = (int8_t)b[1];
        if (a0 < -127) a0 = -127;
        if (a1 < -127) a1 = -127;
    }
    pal[0] = snorm ? a0 * 35 : a0;
    pal[1] = snorm ? a1 * 35 : a1;
    if (a0 > a1) {
        for (int i = 1; i <= 6; i++) {
            pal[i + 1] = snorm ? ((7 - i) * a0 + i * a1) * 5 : ((7 - i) * a0 + i * a1 + 3) / 7;
        }
    } else {
        for (int i = 1; i <= 4; i++) {
            pal[i + 1] = snorm ? ((5 - i) * a0 + i * a1) * 7 : ((5 - i) * a0 + i * a1 + 2) / 5;
        }
        pal[6] = snorm ? -4445 : 0;
        pal[7] = snorm ? 4445 : 255;
    }
    for (int i = 0; i < 16; i++, idx >>= 3) {
        out[i] = pal[idx & 7];
    }
}

static inline uint8_t snorm_to_u8(int v) {
    return (uint8_t)(((v + 4445) * 255 + 4445) / 8890);
}

void bc45_to_rgba8(const uint8_t *blk, uint8_t *out, int pitch, int two, int snorm) {
    int r[16], g[16];
    bc4_block(blk, r, snorm);
    if (two) bc4_block(blk + 8, g, snorm);
    for (int i = 0; i < 16; i++) {
        uint8_t *p = out + (i >> 2) * pitch + (i & 3) * 4;
        p[0] = snorm ? snorm_to_u8(r[i]) : (uint8_t)r[i];
        p[1] = two ? (snorm ? snorm_to_u8(g[i]) : (uint8_t)g[i]) : (uint8_t)(snorm ? 128 : 0);
        p[2] = (uint8_t)(snorm ? 128 : 0);
        p[3] = 255;
    }
}

/* BC6H and BC7 Shared Tables */
static const uint8_t k_part2[64][16] = {
    {0,0,1,1,0,0,1,1,0,0,1,1,0,0,1,1}, {0,0,0,1,0,0,0,1,0,0,0,1,0,0,0,1}, {0,1,1,1,0,1,1,1,0,1,1,1,0,1,1,1}, {0,0,0,1,0,0,1,1,0,0,1,1,0,1,1,1},
    {0,0,0,0,0,0,0,1,0,0,0,1,0,0,1,1}, {0,0,1,1,0,1,1,1,0,1,1,1,1,1,1,1}, {0,0,0,1,0,0,1,1,0,1,1,1,1,1,1,1}, {0,0,0,0,0,0,0,1,0,0,1,1,0,1,1,1},
    {0,0,0,0,0,0,0,0,0,0,0,1,0,0,1,1}, {0,0,1,1,0,1,1,1,1,1,1,1,1,1,1,1}, {0,0,0,0,0,0,0,1,0,1,1,1,1,1,1,1}, {0,0,0,0,0,0,0,0,0,0,0,1,0,1,1,1},
    {0,0,0,1,0,1,1,1,1,1,1,1,1,1,1,1}, {0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1}, {0,0,0,0,1,1,1,1,1,1,1,1,1,1,1,1}, {0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1},
    {0,0,0,0,1,0,0,0,1,1,1,0,1,1,1,1}, {0,1,1,1,0,0,0,1,0,0,0,0,0,0,0,0}, {0,0,0,0,0,0,0,0,1,0,0,0,1,1,1,0}, {0,1,1,1,0,0,1,1,0,0,0,1,0,0,0,0},
    {0,0,1,1,0,0,0,1,0,0,0,0,0,0,0,0}, {0,0,0,0,1,0,0,0,1,1,0,0,1,1,1,0}, {0,0,0,0,0,0,0,0,1,0,0,0,1,1,0,0}, {0,1,1,1,0,0,1,1,0,0,1,1,0,0,0,1},
    {0,0,1,1,0,0,0,1,0,0,0,1,0,0,0,0}, {0,0,0,0,1,0,0,0,1,0,0,0,1,1,0,0}, {0,1,1,0,0,1,1,0,0,1,1,0,0,1,1,0}, {0,0,1,1,0,1,1,0,0,1,1,0,1,1,0,0},
    {0,0,0,1,0,1,1,1,1,1,1,0,1,0,0,0}, {0,0,0,0,1,1,1,1,1,1,1,1,0,0,0,0}, {0,1,1,1,0,0,0,1,1,0,0,0,1,1,1,0}, {0,0,1,1,1,0,0,1,1,0,0,1,1,1,0,0},
    {0,1,0,1,0,1,0,1,0,1,0,1,0,1,0,1}, {0,0,0,0,1,1,1,1,0,0,0,0,1,1,1,1}, {0,1,0,1,1,0,1,0,0,1,0,1,1,0,1,0}, {0,0,1,1,0,0,1,1,1,1,0,0,1,1,0,0},
    {0,0,1,1,1,1,0,0,0,0,1,1,1,1,0,0}, {0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0}, {0,1,1,0,1,0,0,1,0,1,1,0,1,0,0,1}, {0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1},
    {0,1,1,1,0,0,1,1,1,1,0,0,1,1,1,0}, {0,0,0,1,0,0,1,1,1,1,0,0,1,0,0,0}, {0,0,1,1,0,0,1,0,0,1,0,0,1,1,0,0}, {0,0,1,1,1,0,1,1,1,1,0,1,1,1,0,0},
    {0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0}, {0,0,1,1,1,1,0,0,1,1,0,0,0,0,1,1}, {0,1,1,0,0,1,1,0,1,0,0,1,1,0,0,1}, {0,0,0,0,0,1,1,0,0,1,1,0,0,0,0,0},
    {0,1,0,0,1,1,1,0,0,1,0,0,0,0,0,0}, {0,0,1,0,0,1,1,1,0,0,1,0,0,0,0,0}, {0,0,0,0,0,0,1,0,0,1,1,1,0,0,1,0}, {0,0,0,0,0,1,0,0,1,1,1,0,0,1,0,0},
    {0,1,1,0,1,1,0,0,1,0,0,1,0,0,1,1}, {0,0,1,1,0,1,1,0,1,1,0,0,1,0,0,1}, {0,1,1,0,0,0,1,1,1,0,0,1,1,1,0,0}, {0,0,1,1,1,0,0,1,1,1,0,0,0,1,1,0},
    {0,1,1,0,1,1,0,0,1,1,0,0,1,0,0,1}, {0,1,1,0,0,0,1,1,0,0,1,1,1,0,0,1}, {0,1,1,1,1,1,1,0,1,0,0,0,0,0,0,1}, {0,0,0,1,1,0,0,0,1,1,1,0,0,1,1,1},
    {0,0,0,0,1,1,1,1,0,0,1,1,0,0,1,1}, {0,0,1,1,0,0,1,1,1,1,1,1,0,0,0,0}, {0,0,1,0,0,0,1,0,1,1,1,0,1,1,1,0}, {0,1,0,0,0,1,0,0,0,1,1,1,0,1,1,1}
};

static const uint8_t k_part3[64][16] = {
    {0,0,1,1,0,0,1,1,0,2,2,1,2,2,2,2}, {0,0,0,1,0,0,1,1,2,2,1,1,2,2,2,1}, {0,0,0,0,2,0,0,1,2,2,1,1,2,2,1,1}, {0,2,2,2,0,0,2,2,0,0,1,1,0,1,1,1},
    {0,0,0,0,0,0,0,0,1,1,2,2,1,1,2,2}, {0,0,1,1,0,0,1,1,0,0,2,2,0,0,2,2}, {0,0,2,2,0,0,2,2,1,1,1,1,1,1,1,1}, {0,0,1,1,0,0,1,1,2,2,1,1,2,2,1,1},
    {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2}, {0,0,0,0,1,1,1,1,1,1,1,1,2,2,2,2}, {0,0,0,0,1,1,1,1,2,2,2,2,2,2,2,2}, {0,0,1,2,0,0,1,2,0,0,1,2,0,0,1,2},
    {0,1,1,2,0,1,1,2,0,1,1,2,0,1,1,2}, {0,1,2,2,0,1,2,2,0,1,2,2,0,1,2,2}, {0,0,1,1,0,1,1,2,1,1,2,2,1,2,2,2}, {0,0,1,1,2,0,0,1,2,2,0,0,2,2,2,0},
    {0,0,0,1,0,0,1,1,0,1,1,2,1,1,2,2}, {0,1,1,1,0,0,1,1,2,0,0,1,2,2,0,0}, {0,0,0,0,1,1,2,2,1,1,2,2,1,1,2,2}, {0,0,2,2,0,0,2,2,0,0,2,2,1,1,1,1},
    {0,1,1,1,0,1,1,1,0,2,2,2,0,2,2,2}, {0,0,0,1,0,0,0,1,2,2,2,1,2,2,2,1}, {0,0,0,0,0,0,1,1,0,1,2,2,0,1,2,2}, {0,0,0,0,1,1,0,0,2,2,1,0,2,2,1,0},
    {0,1,2,2,0,1,2,2,0,0,1,1,0,0,0,0}, {0,0,1,2,0,0,1,2,1,1,2,2,2,2,2,2}, {0,1,1,0,1,2,2,1,1,2,2,1,0,1,1,0}, {0,0,0,0,0,1,1,0,1,2,2,1,1,2,2,1},
    {0,0,2,2,1,1,0,2,1,1,0,2,0,0,2,2}, {0,1,1,0,0,1,1,0,2,0,0,2,2,2,2,2}, {0,0,1,1,0,1,2,2,0,1,2,2,0,0,1,1}, {0,0,0,0,2,0,0,0,2,2,1,1,2,2,2,1},
    {0,0,0,0,0,0,0,2,1,1,2,2,1,2,2,2}, {0,2,2,2,0,0,2,2,0,0,1,2,0,0,1,1}, {0,0,1,1,0,0,1,2,0,0,2,2,0,2,2,2}, {0,1,2,0,0,1,2,0,0,1,2,0,0,1,2,0},
    {0,0,0,0,1,1,1,1,2,2,2,2,0,0,0,0}, {0,1,2,0,1,2,0,1,2,0,1,2,0,1,2,0}, {0,1,2,0,2,0,1,2,1,2,0,1,0,1,2,0}, {0,0,1,1,2,2,0,0,1,1,2,2,0,0,1,1},
    {0,0,1,1,1,1,2,2,2,2,0,0,0,0,1,1}, {0,1,0,1,0,1,0,1,2,2,2,2,2,2,2,2}, {0,0,0,0,0,0,0,0,2,1,2,1,2,1,2,1}, {0,0,2,2,1,1,2,2,0,0,2,2,1,1,2,2},
    {0,0,2,2,0,0,1,1,0,0,2,2,0,0,1,1}, {0,2,2,0,1,2,2,1,0,2,2,0,1,2,2,1}, {0,1,0,1,2,2,2,2,2,2,2,2,0,1,0,1}, {0,0,0,0,2,1,2,1,2,1,2,1,2,1,2,1},
    {0,1,0,1,0,1,0,1,0,1,0,1,2,2,2,2}, {0,2,2,2,0,1,1,1,0,2,2,2,0,1,1,1}, {0,0,0,2,1,1,1,2,0,0,0,2,1,1,1,2}, {0,0,0,0,2,1,1,2,2,1,1,2,2,1,1,2},
    {0,2,2,2,0,1,1,1,0,1,1,1,0,2,2,2}, {0,0,0,2,1,1,1,2,1,1,1,2,0,0,0,2}, {0,1,1,0,0,1,1,0,0,1,1,0,2,2,2,2}, {0,0,0,0,0,0,0,0,2,1,1,2,2,1,1,2},
    {0,1,1,0,0,1,1,0,2,2,2,2,2,2,2,2}, {0,0,2,2,0,0,1,1,0,0,1,1,0,0,2,2}, {0,0,2,2,1,1,2,2,1,1,2,2,0,0,2,2}, {0,0,0,0,0,0,0,0,0,0,0,0,2,1,1,2},
    {0,0,0,2,0,0,0,1,0,0,0,2,0,0,0,1}, {0,2,2,2,1,2,2,2,0,2,2,2,1,2,2,2}, {0,1,0,1,2,2,2,2,2,2,2,2,2,2,2,2}, {0,1,1,1,2,0,1,1,2,2,0,1,2,2,2,0}
};

static const uint8_t k_anchor2[64] = {
    15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,15, 15, 2, 8, 2, 2, 8, 8,15, 2, 8, 2, 2, 8, 8, 2, 2,
    15,15, 6, 8, 2, 8,15,15, 2, 8, 2, 2, 2,15,15, 6,  6, 2, 6, 8,15,15, 2, 2,15,15,15,15,15, 2, 2,15
};

static const uint8_t k_anchor3a[64] = {
     3, 3,15,15, 8, 3,15,15, 8, 8, 6, 6, 6, 5, 3, 3,  3, 3, 8,15, 3, 3, 6,10, 5, 8, 8, 6, 8, 5,15,15,
     8,15, 3, 5, 6,10, 8,15,15, 3,15, 5,15,15,15,15,  3,15, 5, 5, 5, 8, 5,10, 5,10, 8,13,15,12, 3, 3
};

static const uint8_t k_anchor3b[64] = {
    15, 8, 8, 3,15,15, 3, 8,15,15,15,15,15,15,15, 8, 15, 8,15, 3,15, 8,15, 8, 3,15, 6,10,15,15,10, 8,
    15, 3,15,10,10, 8, 9,10, 6,15, 8,15, 3, 6, 6, 8, 15, 3,15,15,15,15,15,15,15,15,15,15, 3,15,15, 8
};

static const uint8_t k_w2[4] = {0, 21, 43, 64};
static const uint8_t k_w3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
static const uint8_t k_w4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

/* BC6H */
#define F(e, lo, n) {e, lo, n, 0}
#define FR(e, lo, n) {e, lo, n, 1}
enum { R0 = 0, G0, B0, R1, G1, B1, R2, G2, B2, R3, G3, B3 };
typedef struct { uint8_t e, lo, n, rev; } Bc6Field;

static const Bc6Field k_bc6_m1[] = {F(G2,4,1), F(B2,4,1), F(B3,4,1), F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,5), F(G3,4,1), F(G2,0,4), F(G1,0,5), F(B3,0,1), F(G3,0,4), F(B1,0,5), F(B3,1,1), F(B2,0,4), F(R2,0,5), F(B3,2,1), F(R3,0,5), F(B3,3,1)};
static const Bc6Field k_bc6_m2[] = {F(G2,5,1), F(G3,4,1), F(G3,5,1), F(R0,0,7), F(B3,0,1), F(B3,1,1), F(B2,4,1), F(G0,0,7), F(B2,5,1), F(B3,2,1), F(G2,4,1), F(B0,0,7), F(B3,3,1), F(B3,5,1), F(B3,4,1), F(R1,0,6), F(G2,0,4), F(G1,0,6), F(G3,0,4), F(B1,0,6), F(B2,0,4), F(R2,0,6), F(R3,0,6)};
static const Bc6Field k_bc6_m3[] = {F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,5), F(R0,10,1), F(G2,0,4), F(G1,0,4), F(G0,10,1), F(B3,0,1), F(G3,0,4), F(B1,0,4), F(B0,10,1), F(B3,1,1), F(B2,0,4), F(R2,0,5), F(B3,2,1), F(R3,0,5), F(B3,3,1)};
static const Bc6Field k_bc6_m4[] = {F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,4), F(R0,10,1), F(G3,4,1), F(G2,0,4), F(G1,0,5), F(G0,10,1), F(G3,0,4), F(B1,0,4), F(B0,10,1), F(B3,1,1), F(B2,0,4), F(R2,0,4), F(B3,0,1), F(B3,2,1), F(R3,0,4), F(G2,4,1), F(B3,3,1)};
static const Bc6Field k_bc6_m5[] = {F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,4), F(R0,10,1), F(B2,4,1), F(G2,0,4), F(G1,0,4), F(G0,10,1), F(B3,0,1), F(G3,0,4), F(B1,0,5), F(B0,10,1), F(B2,0,4), F(R2,0,4), F(B3,1,1), F(B3,2,1), F(R3,0,4), F(B3,4,1), F(B3,3,1)};
static const Bc6Field k_bc6_m6[] = {F(R0,0,9), F(B2,4,1), F(G0,0,9), F(G2,4,1), F(B0,0,9), F(B3,4,1), F(R1,0,5), F(G3,4,1), F(G2,0,4), F(G1,0,5), F(B3,0,1), F(G3,0,4), F(B1,0,5), F(B3,1,1), F(B2,0,4), F(R2,0,5), F(B3,2,1), F(R3,0,5), F(B3,3,1)};
static const Bc6Field k_bc6_m7[] = {F(R0,0,8), F(G3,4,1), F(B2,4,1), F(G0,0,8), F(B3,2,1), F(G2,4,1), F(B0,0,8), F(B3,3,1), F(B3,4,1), F(R1,0,6), F(G2,0,4), F(G1,0,5), F(B3,0,1), F(G3,0,4), F(B1,0,5), F(B3,1,1), F(B2,0,4), F(R2,0,6), F(R3,0,6)};
static const Bc6Field k_bc6_m8[] = {F(R0,0,8), F(B3,0,1), F(B2,4,1), F(G0,0,8), F(G2,5,1), F(G2,4,1), F(B0,0,8), F(G3,5,1), F(B3,4,1), F(R1,0,5), F(G3,4,1), F(G2,0,4), F(G1,0,6), F(G3,0,4), F(B1,0,5), F(B3,1,1), F(B2,0,4), F(R2,0,5), F(B3,2,1), F(R3,0,5), F(B3,3,1)};
static const Bc6Field k_bc6_m9[] = {F(R0,0,8), F(B3,1,1), F(B2,4,1), F(G0,0,8), F(B2,5,1), F(G2,4,1), F(B0,0,8), F(B3,5,1), F(B3,4,1), F(R1,0,5), F(G3,4,1), F(G2,0,4), F(G1,0,5), F(B3,0,1), F(G3,0,4), F(B1,0,6), F(B2,0,4), F(R2,0,5), F(B3,2,1), F(R3,0,5), F(B3,3,1)};
static const Bc6Field k_bc6_m10[] = {F(R0,0,6), F(G3,4,1), F(B3,0,1), F(B3,1,1), F(B2,4,1), F(G0,0,6), F(G2,5,1), F(B2,5,1), F(B3,2,1), F(G2,4,1), F(B0,0,6), F(G3,5,1), F(B3,3,1), F(B3,5,1), F(B3,4,1), F(R1,0,6), F(G2,0,4), F(G1,0,6), F(G3,0,4), F(B1,0,6), F(B2,0,4), F(R2,0,6), F(R3,0,6)};
static const Bc6Field k_bc6_m11[] = {F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,10), F(G1,0,10), F(B1,0,10)};
static const Bc6Field k_bc6_m12[] = {F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,9), F(R0,10,1), F(G1,0,9), F(G0,10,1), F(B1,0,9), F(B0,10,1)};
static const Bc6Field k_bc6_m13[] = {F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,8), FR(R0,10,2), F(G1,0,8), FR(G0,10,2), F(B1,0,8), FR(B0,10,2)};
static const Bc6Field k_bc6_m14[] = {F(R0,0,10), F(G0,0,10), F(B0,0,10), F(R1,0,4), FR(R0,10,6), F(G1,0,4), FR(G0,10,6), F(B1,0,4), FR(B0,10,6)};
#undef F
#undef FR

typedef struct { const Bc6Field *f; uint8_t nf, epb, dr, dg, db, subsets; } Bc6Mode;
#define M(t, epb, dr, dg, db, s) {t, (uint8_t)(sizeof t / sizeof t[0]), epb, dr, dg, db, s}
static const Bc6Mode k_bc6_modes[14] = {
    M(k_bc6_m1, 10, 5, 5, 5, 2), M(k_bc6_m2, 7, 6, 6, 6, 2), M(k_bc6_m3, 11, 5, 4, 4, 2), M(k_bc6_m4, 11, 4, 5, 4, 2), M(k_bc6_m5, 11, 4, 4, 5, 2),
    M(k_bc6_m6, 9, 5, 5, 5, 2), M(k_bc6_m7, 8, 6, 5, 5, 2), M(k_bc6_m8, 8, 5, 6, 5, 2), M(k_bc6_m9, 8, 5, 5, 6, 2), M(k_bc6_m10, 6, 0, 0, 0, 2),
    M(k_bc6_m11, 10, 0, 0, 0, 1), M(k_bc6_m12, 11, 9, 9, 9, 1), M(k_bc6_m13, 12, 8, 8, 8, 1), M(k_bc6_m14, 16, 4, 4, 4, 1)
};
#undef M

static inline int sext(int v, int bits) { return (v << (32 - bits)) >> (32 - bits); }

static int bc6_unquant(int v, int epb, int is_signed) {
    if (is_signed) {
        int s = 0;
        if (epb >= 16) return v;
        if (v < 0) { s = 1; v = -v; }
        if (v == 0) return 0;
        if (v >= ((1 << (epb - 1)) - 1)) return s ? -0x7FFF : 0x7FFF;
        v = ((v << 15) + 0x4000) >> (epb - 1);
        return s ? -v : v;
    }
    if (epb >= 15) return v;
    if (v == 0) return 0;
    if (v == (1 << epb) - 1) return 0xFFFF;
    return ((v << 16) + 0x8000) >> epb;
}

static uint16_t bc6_finish(int v, int is_signed) {
    if (is_signed) {
        int s = v < 0;
        if (s) v = -v;
        v = (v * 31) >> 5;
        return (uint16_t)(s ? 0x8000 | v : v);
    }
    return (uint16_t)((v * 31) >> 6);
}

void bc6h_block(const uint8_t *b, float *out, int is_signed) {
    int pos = 0;
    int e[12], mode, partition = 0;
    uint32_t mb = br_get(b, &pos, 2);
    memset(e, 0, sizeof e);
    if (mb < 2) mode = (int)mb;
    else {
        mb |= br_get(b, &pos, 3) << 2;
        switch (mb) {
        case 2: mode = 2; break; case 6: mode = 3; break; case 10: mode = 4; break; case 14: mode = 5; break;
        case 18: mode = 6; break; case 22: mode = 7; break; case 26: mode = 8; break; case 30: mode = 9; break;
        case 3: mode = 10; break; case 7: mode = 11; break; case 11: mode = 12; break; case 15: mode = 13; break;
        default:
            for (int i = 0; i < 48; i++) out[i] = 0.0f;
            return;
        }
    }
    const Bc6Mode *m = &k_bc6_modes[mode];
    int subsets = m->subsets;
    int epb = m->epb;
    for (int i = 0; i < m->nf; i++) {
        const Bc6Field *f = &m->f[i];
        e[f->e] |= (int)((f->rev ? br_get_rev(b, &pos, f->n) : br_get(b, &pos, f->n)) << f->lo);
    }
    if (subsets == 2) partition = (int)br_get(b, &pos, 5);
    if (is_signed) { e[R0] = sext(e[R0], epb); e[G0] = sext(e[G0], epb); e[B0] = sext(e[B0], epb); }
    if (m->dr) {
        int mask = (1 << epb) - 1;
        for (int k = 1; k < subsets * 2; k++) {
            e[k * 3 + 0] = sext(e[k * 3 + 0], m->dr); e[k * 3 + 1] = sext(e[k * 3 + 1], m->dg); e[k * 3 + 2] = sext(e[k * 3 + 2], m->db);
            for (int i = 0; i < 3; i++) {
                int v = (e[k * 3 + i] + e[i]) & mask;
                e[k * 3 + i] = is_signed ? sext(v, epb) : v;
            }
        }
    } else if (is_signed) {
        for (int i = 3; i < subsets * 6; i++) e[i] = sext(e[i], epb);
    }
    for (int i = 0; i < subsets * 6; i++) e[i] = bc6_unquant(e[i], epb, is_signed);
    for (int i = 0; i < 16; i++) {
        int s = (subsets == 2) ? k_part2[partition][i] : 0;
        int anchor = (i == 0 || (subsets == 2 && i == k_anchor2[partition]));
        int w = (subsets == 2) ? k_w3[br_get(b, &pos, anchor ? 2 : 3)] : k_w4[br_get(b, &pos, anchor ? 3 : 4)];
        for (int c = 0; c < 3; c++) {
            int a = e[s * 6 + c], bb = e[s * 6 + 3 + c];
            int v = (a * (64 - w) + bb * w + 32) >> 6;
            out[i * 3 + c] = tex_half_to_float(bc6_finish(v, is_signed));
        }
    }
}

/* BC7 */
typedef struct { uint8_t subsets, pbits, rbits, isb, cb, ab, epb, spb, ib, ib2; } Bc7Mode;
static const Bc7Mode k_bc7_modes[8] = {
    {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, {3, 6, 0, 0, 5, 0, 0, 0, 2, 0}, {2, 6, 0, 0, 7, 0, 1, 0, 2, 0},
    {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2}, {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}
};

static inline int expand8(int v, int bits) { v <<= (8 - bits); return v | (v >> bits); }

void bc7_block(const uint8_t *b, uint8_t *out, int pitch) {
    int pos = 0, mode = 0, partition = 0, rot = 0, isb = 0;
    int ep[6][4], idx[16], idx2[16];
    while (mode < 8 && !br_get(b, &pos, 1)) mode++;
    if (mode == 8) {
        for (int i = 0; i < 4; i++) memset(out + i * pitch, 0, 16);
        return;
    }
    const Bc7Mode *m = &k_bc7_modes[mode];
    int ne = m->subsets * 2;
    if (m->pbits) partition = (int)br_get(b, &pos, m->pbits);
    if (m->rbits) rot = (int)br_get(b, &pos, m->rbits);
    if (m->isb) isb = (int)br_get(b, &pos, 1);
    for (int c = 0; c < 3; c++) for (int i = 0; i < ne; i++) ep[i][c] = (int)br_get(b, &pos, m->cb);
    if (m->ab) for (int i = 0; i < ne; i++) ep[i][3] = (int)br_get(b, &pos, m->ab);
    else for (int i = 0; i < ne; i++) ep[i][3] = 255;

    if (m->epb) {
        for (int i = 0; i < ne; i++) {
            int p = (int)br_get(b, &pos, 1);
            for (int c = 0; c < 3; c++) ep[i][c] = ep[i][c] << 1 | p;
            if (m->ab) ep[i][3] = ep[i][3] << 1 | p;
        }
    } else if (m->spb) {
        for (int s = 0; s < m->subsets; s++) {
            int p = (int)br_get(b, &pos, 1);
            for (int i = 0; i < 2; i++) {
                for (int c = 0; c < 3; c++) ep[s * 2 + i][c] = ep[s * 2 + i][c] << 1 | p;
                if (m->ab) ep[s * 2 + i][3] = ep[s * 2 + i][3] << 1 | p;
            }
        }
    }
    for (int i = 0; i < ne; i++) {
        for (int c = 0; c < 3; c++) ep[i][c] = expand8(ep[i][c], m->cb + (m->epb || m->spb));
        if (m->ab) ep[i][3] = expand8(ep[i][3], m->ab + (m->epb || m->spb));
    }
    for (int i = 0; i < 16; i++) {
        int anchor = (i == 0);
        if (m->subsets == 2 && i == k_anchor2[partition]) anchor = 1;
        if (m->subsets == 3 && (i == (partition == 56 ? tex_bc7_p56_anchor : k_anchor3a[partition]) || i == k_anchor3b[partition])) anchor = 1;
        idx[i] = (int)br_get(b, &pos, m->ib - anchor);
    }
    if (m->ib2) {
        for (int i = 0; i < 16; i++) idx2[i] = (int)br_get(b, &pos, m->ib2 - (i == 0));
    }
    for (int i = 0; i < 16; i++) {
        int sub = (m->subsets == 2) ? k_part2[partition][i] : (m->subsets == 3) ? k_part3[partition][i] : 0;
        int px[4];
        const int *e0 = ep[sub * 2], *e1 = ep[sub * 2 + 1];
        int wcol = (m->ib == 2) ? k_w2[idx[i]] : (m->ib == 3) ? k_w3[idx[i]] : k_w4[idx[i]];
        int walp = wcol;
        if (m->ib2) walp = (m->ib2 == 2) ? k_w2[idx2[i]] : k_w3[idx2[i]];
        if (isb) { int t = wcol; wcol = walp; walp = t; }
        for (int c = 0; c < 3; c++) px[c] = (e0[c] * (64 - wcol) + e1[c] * wcol + 32) >> 6;
        px[3] = (e0[3] * (64 - walp) + e1[3] * walp + 32) >> 6;
        if (rot) { int t = px[3]; px[3] = px[rot - 1]; px[rot - 1] = t; }
        uint8_t *p = out + (i >> 2) * pitch + (i & 3) * 4;
        p[0] = (uint8_t)px[0]; p[1] = (uint8_t)px[1]; p[2] = (uint8_t)px[2]; p[3] = (uint8_t)px[3];
    }
}

