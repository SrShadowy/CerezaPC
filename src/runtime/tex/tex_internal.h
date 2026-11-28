/* CerezaPC Internal Texture Decoder Contract
 * Shared bitstream helpers and engine prototypes.
 * Budget: <= 120 lines. */
#ifndef CEREZAPC_TEX_INTERNAL_H
#define CEREZAPC_TEX_INTERNAL_H

#include "tex_decode.h"
#include <string.h>

static inline uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t rd64le(const uint8_t *p) {
    return (uint64_t)rd32le(p) | ((uint64_t)rd32le(p + 4) << 32);
}

static inline uint32_t bits128(const uint8_t *p, int pos, int n) {
    uint64_t v = 0;
    int byte = pos >> 3;
    if (n <= 0 || pos >= 128) return 0;
    if (byte <= 8) memcpy(&v, p + byte, 8);
    else memcpy(&v, p + byte, (size_t)(16 - byte));
    return (uint32_t)((v >> (pos & 7)) & (((uint64_t)1 << n) - 1));
}

#ifdef __cplusplus
extern "C" {
#endif

/* BC decoder and encoder engines */
void bc1_block(const uint8_t *b, uint8_t *out, int pitch, int four_colors, int alpha0);
void bc4_block(const uint8_t *b, int *out, int snorm);
void bc6h_block(const uint8_t *b, float *out, int is_signed);
void bc7_block(const uint8_t *b, uint8_t *out, int pitch);
void bc45_to_rgba8(const uint8_t *blk, uint8_t *out, int pitch, int two, int snorm);

/* ASTC decoder engine */
typedef struct { uint8_t bits, trits, quints; } AstcEnc;
typedef struct { const uint8_t *p; int pos, end; } AstcRd;
typedef struct { int kx[4], ky[4], add[4], count, shift; } AstcPart;

size_t tex_bl_size_padded(int wbytes, int gobs_x, int hrows, int depth, int bw_log2, int bh_log2, int bd_log2);
AstcEnc astc_enc(int level);
int astc_bit_cost(AstcEnc e, int n);
void astc_bise(AstcRd *r, AstcEnc e, int n, uint8_t *out_m, uint8_t *out_tq);
int astc_unquant_color(AstcEnc e, int m, int tq);
int astc_unquant_weight(AstcEnc e, int m, int tq);
void astc_partition_setup(AstcPart *P, int seed, int count, int small_block);
int astc_partition_of(const AstcPart *P, int x, int y);
void astc_block(const uint8_t *blk, uint8_t *out, int pitch, int bw, int bh, int srgb);

#ifdef __cplusplus
}
#endif

#endif /* CEREZAPC_TEX_INTERNAL_H */
