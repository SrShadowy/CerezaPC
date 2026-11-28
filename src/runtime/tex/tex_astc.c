/* CerezaPC ASTC (LDR/HDR, 2D) Software Texture Decoding Engine
 * Pure C11/POSIX implementation.
 * Budget: <= 450 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tex_decode.h"
#include "tex_internal.h"

unsigned tex_astc_hdr_blocks = 0;
unsigned tex_astc_bad_blocks = 0;
int tex_astc_test_full_bise = 0;

static const uint16_t k_astc_levels[21] = {
    2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32, 40, 48, 64, 80, 96, 128, 160, 192, 256
};

static inline uint32_t ar_get(AstcRd *r, int n) {
    int avail = r->end - r->pos;
    uint32_t v = bits128(r->p, r->pos, n < avail ? n : avail);
    r->pos += n;
    return v;
}

static inline int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static inline int clamp12(int v) { return v < 0 ? 0 : v > 0xFFF ? 0xFFF : v; }

static void bit_transfer_signed(int *a, int *b) {
    *b >>= 1; *b |= *a & 0x80; *a >>= 1; *a &= 0x3F;
    if (*a & 0x20) *a -= 0x40;
}

static void blue_contract(int *e) {
    e[0] = (e[0] + e[2]) >> 1;
    e[1] = (e[1] + e[2]) >> 1;
}

static void hdr_rgbo(const int *v, int *e0, int *e1) {
    int modeval = ((v[0] & 0xC0) >> 6) | ((v[1] & 0x80) >> 5) | ((v[2] & 0x80) >> 4);
    int majcomp = (modeval & 0xC) != 0xC ? modeval >> 2 : (modeval != 0xF ? modeval & 3 : 0);
    int mode = (modeval & 0xC) != 0xC ? modeval & 3 : (modeval != 0xF ? 4 : 5);
    int red = v[0] & 0x3F, green = v[1] & 0x1F, blue = v[2] & 0x1F, scale = v[3] & 0x1F;
    int x0 = (v[1] >> 6) & 1, x1 = (v[1] >> 5) & 1, x2 = (v[2] >> 6) & 1, x3 = (v[2] >> 5) & 1;
    int x4 = (v[3] >> 7) & 1, x5 = (v[3] >> 6) & 1, x6 = (v[3] >> 5) & 1, ohm = 1 << mode;
    if (ohm & 0x30) green |= x0 << 6; if (ohm & 0x3A) green |= x1 << 5;
    if (ohm & 0x30) blue |= x2 << 6;  if (ohm & 0x3A) blue |= x3 << 5;
    if (ohm & 0x3D) scale |= x6 << 5; if (ohm & 0x2D) scale |= x5 << 6;
    if (ohm & 0x04) scale |= x4 << 7; if (ohm & 0x3B) red |= x4 << 6;
    if (ohm & 0x04) red |= x3 << 6;   if (ohm & 0x10) red |= x5 << 7;
    if (ohm & 0x0F) red |= x2 << 7;   if (ohm & 0x05) red |= x1 << 8;
    if (ohm & 0x0A) red |= x0 << 8;   if (ohm & 0x05) red |= x0 << 9;
    if (ohm & 0x02) red |= x6 << 9;   if (ohm & 0x01) red |= x3 << 10;
    if (ohm & 0x02) red |= x5 << 10;
    static const int sh[6] = {1, 1, 2, 3, 4, 5};
    red <<= sh[mode]; green <<= sh[mode]; blue <<= sh[mode]; scale <<= sh[mode];
    if (mode != 5) { green = red - green; blue = red - blue; }
    if (majcomp == 1) { int t = red; red = green; green = t; }
    else if (majcomp == 2) { int t = red; red = blue; blue = t; }
    e1[0] = clamp12(red); e1[1] = clamp12(green); e1[2] = clamp12(blue);
    e0[0] = clamp12(red - scale); e0[1] = clamp12(green - scale); e0[2] = clamp12(blue - scale);
}

static inline int sext_local(int v, int bits) { return (v << (32 - bits)) >> (32 - bits); }

static void hdr_rgb(const int *v, int *e0, int *e1) {
    int modeval = ((v[1] & 0x80) >> 7) | ((v[2] & 0x80) >> 6) | ((v[3] & 0x80) >> 5);
    int majcomp = ((v[4] & 0x80) >> 7) | ((v[5] & 0x80) >> 6);
    if (majcomp == 3) {
        e0[0] = v[0] << 4; e0[1] = v[2] << 4; e0[2] = (v[4] & 0x7F) << 5;
        e1[0] = v[1] << 4; e1[1] = v[3] << 4; e1[2] = (v[5] & 0x7F) << 5;
        return;
    }
    static const int dbits[8] = {7, 6, 7, 6, 5, 6, 5, 6};
    int a = v[0] | ((v[1] & 0x40) << 2), b0 = v[2] & 0x3F, b1 = v[3] & 0x3F, c = v[1] & 0x3F, d0 = v[4] & 0x1F, d1 = v[5] & 0x1F;
    int x0 = (v[2] >> 6) & 1, x1 = (v[3] >> 6) & 1, x2 = (v[4] >> 6) & 1, x3 = (v[5] >> 6) & 1, x4 = (v[4] >> 5) & 1, x5 = (v[5] >> 5) & 1, ohm = 1 << modeval;
    if (ohm & 0xA4) a |= x0 << 9; if (ohm & 0x08) a |= x2 << 9; if (ohm & 0x50) a |= x4 << 9;
    if (ohm & 0x50) a |= x5 << 10; if (ohm & 0xA0) a |= x1 << 10; if (ohm & 0xC0) a |= x2 << 11;
    if (ohm & 0x04) c |= x1 << 6; if (ohm & 0xE8) c |= x3 << 6; if (ohm & 0x20) c |= x2 << 7;
    if (ohm & 0x5B) b0 |= x0 << 6; if (ohm & 0x5B) b1 |= x1 << 6; if (ohm & 0x12) b0 |= x2 << 7; if (ohm & 0x12) b1 |= x3 << 7;
    if (ohm & 0xAF) { d0 |= x4 << 5; d1 |= x5 << 5; }
    if (ohm & 0x05) { d0 |= x2 << 6; d1 |= x3 << 6; }
    d0 = sext_local(d0, dbits[modeval]); d1 = sext_local(d1, dbits[modeval]);
    int sh = (modeval >> 1) ^ 3;
    a <<= sh; b0 <<= sh; b1 <<= sh; c <<= sh; d0 <<= sh; d1 <<= sh;
    int r1 = a, g1 = a - b0, bl1 = a - b1, r0 = a - c, g0 = a - b0 - c - d0, bl0 = a - b1 - c - d1;
    int q0[3] = {clamp12(r0), clamp12(g0), clamp12(bl0)};
    int q1[3] = {clamp12(r1), clamp12(g1), clamp12(bl1)};
    if (majcomp == 1) { int t = q0[0]; q0[0] = q0[1]; q0[1] = t; t = q1[0]; q1[0] = q1[1]; q1[1] = t; }
    else if (majcomp == 2) { int t = q0[0]; q0[0] = q0[2]; q0[2] = t; t = q1[0]; q1[0] = q1[2]; q1[2] = t; }
    for (int i = 0; i < 3; i++) { e0[i] = q0[i]; e1[i] = q1[i]; }
}

static void hdr_alpha(int v6, int v7, int *a0, int *a1) {
    int sel = ((v6 >> 7) & 1) | ((v7 >> 6) & 2);
    v6 &= 0x7F; v7 &= 0x7F;
    if (sel == 3) { *a0 = v6 << 5; *a1 = v7 << 5; return; }
    v6 |= (v7 << (sel + 1)) & 0x780;
    v7 &= 0x3F >> sel; v7 ^= 32 >> sel; v7 -= 32 >> sel;
    v6 <<= 4 - sel; v7 <<= 4 - sel; v7 += v6;
    *a0 = v6; *a1 = clamp12(v7);
}

static int astc_endpoints(int cem, const int *v, int *e0, int *e1) {
    switch (cem) {
    case 2: {
        int y0 = (v[1] >= v[0]) ? v[0] << 4 : (v[1] << 4) + 8;
        int y1 = (v[1] >= v[0]) ? v[1] << 4 : (v[0] << 4) - 8;
        e0[0] = e0[1] = e0[2] = y0; e1[0] = e1[1] = e1[2] = y1;
        e0[3] = e1[3] = 0x780; return 3;
    }
    case 3: {
        int y0 = (v[0] & 0x80) ? (((v[1] & 0xE0) << 4) | ((v[0] & 0x7F) << 2)) : (((v[1] & 0xF0) << 4) | ((v[0] & 0x7F) << 1));
        int d = (v[0] & 0x80) ? (v[1] & 0x1F) << 2 : (v[1] & 0x0F) << 1;
        e0[0] = e0[1] = e0[2] = y0; e1[0] = e1[1] = e1[2] = clamp12(y0 + d);
        e0[3] = e1[3] = 0x780; return 3;
    }
    case 7: hdr_rgbo(v, e0, e1); e0[3] = e1[3] = 0x780; return 3;
    case 11: hdr_rgb(v, e0, e1); e0[3] = e1[3] = 0x780; return 3;
    case 14: hdr_rgb(v, e0, e1); e0[3] = v[6]; e1[3] = v[7]; return 1;
    case 15: hdr_rgb(v, e0, e1); hdr_alpha(v[6], v[7], &e0[3], &e1[3]); return 3;
    case 0: e0[0] = e0[1] = e0[2] = v[0]; e1[0] = e1[1] = e1[2] = v[1]; e0[3] = e1[3] = 255; break;
    case 1: { int l0 = (v[0] >> 2) | (v[1] & 0xC0), l1 = l0 + (v[1] & 0x3F); if (l1 > 255) l1 = 255;
              e0[0] = e0[1] = e0[2] = l0; e1[0] = e1[1] = e1[2] = l1; e0[3] = e1[3] = 255; } break;
    case 4: e0[0] = e0[1] = e0[2] = v[0]; e0[3] = v[2]; e1[0] = e1[1] = e1[2] = v[1]; e1[3] = v[3]; break;
    case 5: { int a[4] = {v[0], v[1], v[2], v[3]}; bit_transfer_signed(&a[1], &a[0]); bit_transfer_signed(&a[3], &a[2]);
              e0[0] = e0[1] = e0[2] = clamp255(a[0]); e0[3] = clamp255(a[2]); e1[0] = e1[1] = e1[2] = clamp255(a[0] + a[1]); e1[3] = clamp255(a[2] + a[3]); } break;
    case 6: e0[0] = v[0] * v[3] >> 8; e0[1] = v[1] * v[3] >> 8; e0[2] = v[2] * v[3] >> 8; e0[3] = 255; e1[0] = v[0]; e1[1] = v[1]; e1[2] = v[2]; e1[3] = 255; break;
    case 8:
        if (v[1] + v[3] + v[5] >= v[0] + v[2] + v[4]) { e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; }
        else { e0[0] = v[1]; e0[1] = v[3]; e0[2] = v[5]; e1[0] = v[0]; e1[1] = v[2]; e1[2] = v[4]; blue_contract(e0); blue_contract(e1); }
        e0[3] = e1[3] = 255; break;
    case 9: { int a[6] = {v[0], v[1], v[2], v[3], v[4], v[5]};
              bit_transfer_signed(&a[1], &a[0]); bit_transfer_signed(&a[3], &a[2]); bit_transfer_signed(&a[5], &a[4]);
              if (a[1] + a[3] + a[5] >= 0) { e0[0] = a[0]; e0[1] = a[2]; e0[2] = a[4]; e1[0] = a[0] + a[1]; e1[1] = a[2] + a[3]; e1[2] = a[4] + a[5]; }
              else { e0[0] = a[0] + a[1]; e0[1] = a[2] + a[3]; e0[2] = a[4] + a[5]; e1[0] = a[0]; e1[1] = a[2]; e1[2] = a[4]; blue_contract(e0); blue_contract(e1); }
              for (int i = 0; i < 3; i++) { e0[i] = clamp255(e0[i]); e1[i] = clamp255(e1[i]); }
              e0[3] = e1[3] = 255; } break;
    case 10: e0[0] = v[0] * v[3] >> 8; e0[1] = v[1] * v[3] >> 8; e0[2] = v[2] * v[3] >> 8; e0[3] = v[4]; e1[0] = v[0]; e1[1] = v[1]; e1[2] = v[2]; e1[3] = v[5]; break;
    case 12:
        if (v[1] + v[3] + v[5] >= v[0] + v[2] + v[4]) { e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = v[6]; e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = v[7]; }
        else { e0[0] = v[1]; e0[1] = v[3]; e0[2] = v[5]; e0[3] = v[7]; e1[0] = v[0]; e1[1] = v[2]; e1[2] = v[4]; e1[3] = v[6]; blue_contract(e0); blue_contract(e1); }
        break;
    case 13: { int a[8] = {v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]};
              bit_transfer_signed(&a[1], &a[0]); bit_transfer_signed(&a[3], &a[2]); bit_transfer_signed(&a[5], &a[4]); bit_transfer_signed(&a[7], &a[6]);
              if (a[1] + a[3] + a[5] >= 0) { e0[0] = a[0]; e0[1] = a[2]; e0[2] = a[4]; e0[3] = a[6]; e1[0] = a[0] + a[1]; e1[1] = a[2] + a[3]; e1[2] = a[4] + a[5]; e1[3] = a[6] + a[7]; }
              else { e0[0] = a[0] + a[1]; e0[1] = a[2] + a[3]; e0[2] = a[4] + a[5]; e0[3] = a[6] + a[7]; e1[0] = a[0]; e1[1] = a[2]; e1[2] = a[4]; e1[3] = a[6]; blue_contract(e0); blue_contract(e1); }
              for (int i = 0; i < 4; i++) { e0[i] = clamp255(e0[i]); e1[i] = clamp255(e1[i]); }
            } break;
    }
    return 0;
}

static uint8_t lns_to_u8(int c) {
    int E = (c & 0xF800) >> 11, m = c & 0x7FF;
    int mt = m < 512 ? 3 * m : m < 1536 ? 4 * m - 512 : 5 * m - 2048;
    int h = (E << 10) + (mt >> 3);
    if (h > 0x7BFF) h = 0x7BFF;
    float f = tex_half_to_float((uint16_t)h);
    return (uint8_t)(f <= 0 ? 0 : f >= 1 ? 255 : (int)(f * 255.0f + 0.5f));
}

static void astc_fill(uint8_t *out, int pitch, int bw, int bh, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    for (int y = 0; y < bh; y++) {
        for (int x = 0; x < bw; x++) {
            uint8_t *p = out + y * pitch + x * 4;
            p[0] = r; p[1] = g; p[2] = b; p[3] = a;
        }
    }
}

void astc_block(const uint8_t *blk, uint8_t *out, int pitch, int bw, int bh, int srgb) {
    AstcRd r = {blk, 0, 128};
    uint32_t mode = ar_get(&r, 11);
    int gw, gh, dual = 0, high, R, layout, wlevel, nparts, part_index = 0, cem[4] = {0}, base_cem = 0;
    int nweights, wbits, extra = 0, ccs = 0, color_start, color_bits, nvals = 0, cidx, clevel = -1;
    uint8_t cm[18], ctq[18], wm[128], wtq[128], cbuf[16], wbuf[16];
    int cv[18], e0[4][4], e1[4][4], wq[2][144], wt[2][144], hdr[4] = {0};
    AstcEnc cenc = {0, 0, 0}, wenc;
    AstcRd cr, wr;
    AstcPart parts;
    int small = bw * bh < 31;

    if ((mode & 0x1FF) == 0x1FC) {
        int vhdr = (mode >> 9) & 1;
        if (!(mode & 0x400) || !ar_get(&r, 1)) {
            tex_astc_bad_blocks++; astc_fill(out, pitch, bw, bh, 0, 0, 0, 0); return;
        }
        ar_get(&r, 13); ar_get(&r, 13); ar_get(&r, 13); ar_get(&r, 13);
        uint32_t c[4]; uint8_t px[4];
        for (int i = 0; i < 4; i++) c[i] = ar_get(&r, 16);
        if (vhdr) {
            tex_astc_hdr_blocks++;
            for (int i = 0; i < 4; i++) {
                float f = tex_half_to_float((uint16_t)c[i]);
                px[i] = (uint8_t)(f <= 0 ? 0 : f >= 1 ? 255 : (int)(f * 255.0f + 0.5f));
            }
        } else {
            for (int i = 0; i < 4; i++) px[i] = (uint8_t)(c[i] >> 8);
        }
        astc_fill(out, pitch, bw, bh, px[0], px[1], px[2], px[3]);
        return;
    }
    if ((mode & 0xF) == 0 || ((mode & 3) == 0 && (mode & 0x1C0) == 0x1C0)) goto bad;
    if (mode & 3) {
        if (mode & 8) layout = (mode & 4) ? ((mode & 0x100) ? 4 : 3) : 2;
        else layout = (mode & 4) ? 1 : 0;
    } else {
        if (mode & 0x100) layout = (mode & 0x80) ? ((mode & 0x20) ? 8 : 7) : 9;
        else layout = (mode & 0x80) ? 6 : 5;
    }
    R = (int)((mode >> 4) & 1);
    R |= (layout < 5) ? (int)(mode & 3) << 1 : (int)(mode & 0xC) >> 1;
    int A = (int)(mode >> 5) & 3, B = (int)(mode >> 7) & 3;
    switch (layout) {
    case 0: gw = B + 4; gh = A + 2; break; case 1: gw = B + 8; gh = A + 2; break;
    case 2: gw = A + 2; gh = B + 8; break; case 3: gw = A + 2; gh = (B & 1) + 6; break;
    case 4: gw = (B & 1) + 2; gh = A + 2; break; case 5: gw = 12; gh = A + 2; break;
    case 6: gw = A + 2; gh = 12; break; case 7: gw = 6; gh = 10; break; case 8: gw = 10; gh = 6; break;
    default: gw = A + 6; gh = (int)((mode >> 9) & 3) + 6; break;
    }
    dual = (layout != 9 && (mode & 0x400) != 0);
    high = (layout != 9 && (mode & 0x200) != 0);
    static const uint8_t lo[6] = {2, 3, 4, 5, 6, 8}, hi[6] = {10, 12, 16, 20, 24, 32};
    wlevel = high ? hi[R - 2] : lo[R - 2];
    if (gw > bw || gh > bh) goto bad;
    nweights = gw * gh * (dual ? 2 : 1);
    wenc = astc_enc(wlevel);
    wbits = astc_bit_cost(wenc, nweights);
    if (nweights > 64 || wbits < 24 || wbits > 96) goto bad;
    nparts = (int)ar_get(&r, 2) + 1;
    if (nparts == 4 && dual) goto bad;
    if (nparts == 1) { cem[0] = (int)ar_get(&r, 4); color_start = 17; }
    else { part_index = (int)ar_get(&r, 10); base_cem = (int)ar_get(&r, 6); color_start = 29; }
    if (nparts > 1 && (base_cem & 3)) extra = 3 * nparts - 4;
    color_bits = 128 - wbits - extra - (dual ? 2 : 0) - color_start;
    if (color_bits < 0) goto bad;
    {
        AstcRd c2 = {blk, 128 - wbits - extra, 128};
        if (nparts > 1) {
            if (base_cem & 3) {
                int bits = base_cem | ((int)ar_get(&c2, extra) << 6), cls = (base_cem & 3) - 1, C[4], Mv[4];
                bits >>= 2;
                for (int i = 0; i < nparts; i++) { C[i] = bits & 1; bits >>= 1; }
                for (int i = 0; i < nparts; i++) { Mv[i] = bits & 3; bits >>= 2; }
                for (int i = 0; i < nparts; i++) cem[i] = ((cls + C[i]) << 2) | Mv[i];
            } else for (int i = 0; i < nparts; i++) cem[i] = base_cem >> 2;
        }
        if (dual) { AstcRd c3 = {blk, 128 - wbits - extra - 2, 128}; ccs = (int)ar_get(&c3, 2); }
    }
    for (int i = 0; i < nparts; i++) nvals += ((cem[i] >> 2) + 1) * 2;
    if (nvals > 18) goto bad;
    for (int i = 20; i >= 0; i--) {
        AstcEnc e = astc_enc(k_astc_levels[i]);
        if (astc_bit_cost(e, nvals) <= color_bits) { clevel = i; cenc = e; break; }
    }
    if (clevel < 0) goto bad;
    memset(cbuf, 0, sizeof cbuf);
    for (int i = 0; i < color_bits; i += 32) {
        uint32_t v = bits128(blk, color_start + i, color_bits - i < 32 ? color_bits - i : 32);
        cbuf[i >> 3] = (uint8_t)v; cbuf[(i >> 3) + 1] = (uint8_t)(v >> 8);
        cbuf[(i >> 3) + 2] = (uint8_t)(v >> 16); cbuf[(i >> 3) + 3] = (uint8_t)(v >> 24);
    }
    cr.p = cbuf; cr.pos = 0; cr.end = color_bits;
    astc_bise(&cr, cenc, nvals, cm, ctq);
    for (int i = 0; i < nvals; i++) cv[i] = astc_unquant_color(cenc, cm[i], ctq[i]);
    for (int i = 0, cidx = 0; i < nparts; i++) {
        hdr[i] = astc_endpoints(cem[i], cv + cidx, e0[i], e1[i]);
        cidx += ((cem[i] >> 2) + 1) * 2;
    }
    if (hdr[0] | hdr[1] | hdr[2] | hdr[3]) tex_astc_hdr_blocks++;
    for (int i = 0; i < 16; i++) {
        uint8_t v = blk[15 - i];
        v = (uint8_t)(((v * 0x80200802ULL) & 0x0884422110ULL) * 0x0101010101ULL >> 32);
        wbuf[i] = v;
    }
    wr.p = wbuf; wr.pos = 0; wr.end = wbits;
    astc_bise(&wr, wenc, nweights, wm, wtq);
    for (int i = 0; i < gw * gh; i++) {
        if (dual) {
            wq[0][i] = astc_unquant_weight(wenc, wm[2 * i], wtq[2 * i]);
            wq[1][i] = astc_unquant_weight(wenc, wm[2 * i + 1], wtq[2 * i + 1]);
        } else wq[0][i] = astc_unquant_weight(wenc, wm[i], wtq[i]);
    }
    int Ds = (1024 + bw / 2) / (bw - 1);
    int Dt = (1024 + bh / 2) / (bh - 1);
    for (int p = 0; p <= dual; p++) {
        for (int y = 0; y < bh; y++) {
            for (int x = 0; x < bw; x++) {
                int cs = Ds * x, ct = Dt * y;
                int gs = (cs * (gw - 1) + 32) >> 6, gt = (ct * (gh - 1) + 32) >> 6;
                int js = gs >> 4, fs = gs & 15, jt = gt >> 4, ft = gt & 15;
                int w11 = (fs * ft + 8) >> 4, w10 = ft - w11, w01 = fs - w11, w00 = 16 - fs - ft + w11;
                int v0 = js + jt * gw;
                int p00 = wq[p][v0];
                int p01 = (js + 1 < gw) ? wq[p][v0 + 1] : 0;
                int p10 = (jt + 1 < gh) ? wq[p][v0 + gw] : 0;
                int p11 = (js + 1 < gw && jt + 1 < gh) ? wq[p][v0 + gw + 1] : 0;
                wt[p][y * bw + x] = (p00 * w00 + p01 * w01 + p10 * w10 + p11 * w11 + 8) >> 4;
            }
        }
    }
    astc_partition_setup(&parts, part_index, nparts, small);
    for (int i = 0; i < nparts; i++) {
        for (int p = 0; p < 4; p++) {
            if (hdr[i] >> (p == 3) & 1) { e0[i][p] <<= 4; e1[i][p] <<= 4; continue; }
            e0[i][p] = srgb ? (e0[i][p] << 8) | 0x80 : (e0[i][p] << 8) | e0[i][p];
            e1[i][p] = srgb ? (e1[i][p] << 8) | 0x80 : (e1[i][p] << 8) | e1[i][p];
        }
    }
    for (int y = 0; y < bh; y++) {
        for (int x = 0; x < bw; x++) {
            int part = astc_partition_of(&parts, x, y);
            int w0 = wt[0][y * bw + x], w1 = dual ? wt[1][y * bw + x] : w0;
            uint8_t *px = out + y * pitch + x * 4;
            for (int c = 0; c < 4; c++) {
                int w = (dual && c == ccs) ? w1 : w0;
                int v = (e0[part][c] * (64 - w) + e1[part][c] * w + 32) >> 6;
                px[c] = (hdr[part] >> (c == 3) & 1) ? lns_to_u8(v) : (uint8_t)(srgb ? v >> 8 : v == 65535 ? 255 : (v * 255 + 32768) >> 16);
            }
        }
    }
    return;
bad:
    tex_astc_bad_blocks++;
    astc_fill(out, pitch, bw, bh, 0, 0, 0, 0);
}
