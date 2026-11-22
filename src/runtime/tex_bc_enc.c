/* CerezaPC BC3 and BC7 Software Texture Encoders
 * Pure C11/POSIX implementation.
 * Budget: <= 200 lines. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tex_decode.h"
#include "tex_internal.h"

static uint16_t to565(int r, int g, int b) {
    return (uint16_t)(((r * 31 + 127) / 255) << 11 | ((g * 63 + 127) / 255) << 5 | ((b * 31 + 127) / 255));
}

static void from565(uint16_t c, int *o) {
    o[0] = (c >> 11) * 255 / 31;
    o[1] = ((c >> 5) & 63) * 255 / 63;
    o[2] = (c & 31) * 255 / 31;
}

static void bc3_block_enc(const uint8_t px[16][4], uint8_t *out) {
    int mn[4] = {255, 255, 255, 255}, mx[4] = {0, 0, 0, 0}, mean[3] = {0, 0, 0};
    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 4; c++) {
            if (px[i][c] < mn[c]) mn[c] = px[i][c];
            if (px[i][c] > mx[c]) mx[c] = px[i][c];
        }
    }
    if (mx[3] > mn[3]) {
        out[0] = (uint8_t)mx[3];
        out[1] = (uint8_t)mn[3];
        uint64_t ai = 0;
        for (int i = 0; i < 16; i++) {
            int t = ((px[i][3] - mn[3]) * 14 + (mx[3] - mn[3])) / (2 * (mx[3] - mn[3]));
            ai |= (uint64_t)(t == 7 ? 0 : t == 0 ? 1 : 8 - t) << (3 * i);
        }
        for (int k = 0; k < 6; k++) out[2 + k] = (uint8_t)(ai >> (8 * k));
    } else {
        out[0] = (uint8_t)mx[3];
        out[1] = (uint8_t)(mx[3] > 0 ? mx[3] - 1 : 0);
        for (int k = 0; k < 6; k++) out[2 + k] = 0;
    }
    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 3; c++) mean[c] += px[i][c];
    }
    int cov[3] = {0, 0, 0};
    for (int i = 0; i < 16; i++) {
        int g = px[i][1] * 16 - mean[1];
        cov[0] += (px[i][0] * 16 - mean[0]) * g;
        cov[2] += (px[i][2] * 16 - mean[2]) * g;
    }
    for (int c = 0; c < 3; c++) {
        int in = (mx[c] - mn[c]) >> 4;
        mn[c] += in;
        mx[c] -= in;
    }
    for (int c = 0; c < 3; c += 2) {
        if (cov[c] < 0) {
            int t = mn[c];
            mn[c] = mx[c];
            mx[c] = t;
        }
    }
    uint16_t c0 = to565(mx[0], mx[1], mx[2]);
    uint16_t c1 = to565(mn[0], mn[1], mn[2]);
    uint32_t ci = 0;
    if (c0 <= c1) {
        if (c0 == c1) {
            c0 = (c0 < 0xffff) ? c0 + 1 : c0;
            c1 = (c0 > 0) ? c0 - 1 : 0;
        } else {
            uint16_t t = c0;
            c0 = c1;
            c1 = t;
        }
    }
    if (c0 != c1) {
        int e0[3], e1[3], d[3], dd = 0;
        from565(c0, e0);
        from565(c1, e1);
        for (int c = 0; c < 3; c++) {
            d[c] = e0[c] - e1[c];
            dd += d[c] * d[c];
        }
        for (int i = 0; i < 16; i++) {
            int p = 0;
            for (int c = 0; c < 3; c++) p += (px[i][c] - e1[c]) * d[c];
            int t = (p * 6 + dd) / (2 * dd);
            if (t < 0) t = 0;
            if (t > 3) t = 3;
            static const uint8_t code[4] = {1, 3, 2, 0};
            ci |= (uint32_t)code[t] << (2 * i);
        }
    }
    out[8] = (uint8_t)c0;
    out[9] = (uint8_t)(c0 >> 8);
    out[10] = (uint8_t)c1;
    out[11] = (uint8_t)(c1 >> 8);
    for (int k = 0; k < 4; k++) out[12 + k] = (uint8_t)(ci >> (8 * k));
}

void tex_encode_bc3(const uint8_t *rgba, int w, int h, uint8_t *dst) {
    uint8_t px[16][4];
    for (int by = 0; by < h; by += 4) {
        for (int bx = 0; bx < w; bx += 4, dst += 16) {
            for (int i = 0; i < 16; i++) {
                int x = bx + (i & 3), y = by + (i >> 2);
                memcpy(px[i], rgba + ((size_t)(y < h ? y : h - 1) * w + (x < w ? x : w - 1)) * 4, 4);
            }
            bc3_block_enc((const uint8_t (*)[4])px, dst);
        }
    }
}

static void put_bits(uint8_t *o, int *pos, unsigned v, int n) {
    for (int i = 0; i < n; i++, (*pos)++) {
        if ((v >> i) & 1) o[*pos >> 3] |= (uint8_t)(1 << (*pos & 7));
    }
}

static void bc7_block_enc(const uint8_t px[16][4], uint8_t *out) {
    static const uint8_t wt[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
    int mn[4] = {255, 255, 255, 255}, mx[4] = {0, 0, 0, 0}, mean[4] = {0, 0, 0, 0}, cov[4] = {0, 0, 0, 0};
    for (int i = 0; i < 16; i++) {
        for (int c = 0; c < 4; c++) {
            if (px[i][c] < mn[c]) mn[c] = px[i][c];
            if (px[i][c] > mx[c]) mx[c] = px[i][c];
            mean[c] += px[i][c];
        }
    }
    for (int i = 0; i < 16; i++) {
        int g = px[i][1] * 16 - mean[1];
        for (int c = 0; c < 4; c++) cov[c] += (px[i][c] - mean[c]) * g;
    }
    int e[2][4], q[2][4], p[2], dd = 0, d[4], idx[16];
    for (int c = 0; c < 4; c++) {
        int s = cov[c] < 0;
        e[s][c] = mn[c];
        e[!s][c] = mx[c];
    }
    for (int k = 0; k < 2; k++) {
        int low = 0;
        for (int c = 0; c < 4; c++) low += e[k][c] & 1;
        p[k] = low >= 2;
        for (int c = 0; c < 4; c++) {
            int v = (e[k][c] - p[k] + 1) >> 1;
            q[k][c] = v < 0 ? 0 : v > 127 ? 127 : v;
        }
    }
    for (int c = 0; c < 4; c++) {
        d[c] = (q[1][c] * 2 + p[1]) - (q[0][c] * 2 + p[0]);
        dd += d[c] * d[c];
    }
    for (int i = 0; i < 16; i++) {
        int t = 0, b = 0;
        for (int c = 0; c < 4; c++) t += (px[i][c] - (q[0][c] * 2 + p[0])) * d[c];
        if (dd) {
            t = t * 64 / dd;
            for (int w = 0, bd = 1 << 30; w < 16; w++) {
                int a = abs(t - wt[w]);
                if (a < bd) { bd = a; b = w; }
            }
        }
        idx[i] = b;
    }
    int flip = idx[0] >= 8;
    memset(out, 0, 16);
    int pos = 0;
    put_bits(out, &pos, 1u << 6, 7);
    for (int c = 0; c < 4; c++) {
        put_bits(out, &pos, (unsigned)q[flip][c], 7);
        put_bits(out, &pos, (unsigned)q[!flip][c], 7);
    }
    put_bits(out, &pos, (unsigned)p[flip], 1);
    put_bits(out, &pos, (unsigned)p[!flip], 1);
    for (int i = 0; i < 16; i++) {
        put_bits(out, &pos, (unsigned)(flip ? 15 - idx[i] : idx[i]), i ? 4 : 3);
    }
}

void tex_encode_bc7(const uint8_t *rgba, int w, int h, uint8_t *dst) {
    uint8_t px[16][4];
    for (int by = 0; by < h; by += 4) {
        for (int bx = 0; bx < w; bx += 4, dst += 16) {
            for (int i = 0; i < 16; i++) {
                int x = bx + (i & 3), y = by + (i >> 2);
                memcpy(px[i], rgba + ((size_t)(y < h ? y : h - 1) * w + (x < w ? x : w - 1)) * 4, 4);
            }
            bc7_block_enc((const uint8_t (*)[4])px, dst);
        }
    }
}
