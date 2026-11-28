/* CerezaPC ASTC BISE, Quantization, and Partitioning Subsystem
 * Pure C11/POSIX implementation.
 * Budget: <= 250 lines. */
#include "tex_internal.h"

extern int tex_astc_test_full_bise;

AstcEnc astc_enc(int level) {
    AstcEnc e = {0, 0, 0};
    int b = 0, l = level;
    if (level % 3 == 0 && ((level / 3) & (level / 3 - 1)) == 0) {
        e.trits = 1;
        l = level / 3;
    } else if (level % 5 == 0 && ((level / 5) & (level / 5 - 1)) == 0) {
        e.quints = 1;
        l = level / 5;
    }
    while (l > 1) {
        l >>= 1;
        b++;
    }
    e.bits = (uint8_t)b;
    return e;
}

int astc_bit_cost(AstcEnc e, int n) {
    return e.bits * n + (e.trits ? (n * 8 + 4) / 5 : e.quints ? (n * 7 + 2) / 3 : 0);
}

static inline uint32_t ar_get(AstcRd *r, int n) {
    int avail = r->end - r->pos;
    uint32_t v = bits128(r->p, r->pos, n < avail ? n : avail);
    r->pos += n;
    return v;
}

void astc_bise(AstcRd *r, AstcEnc e, int n, uint8_t *out_m, uint8_t *out_tq) {
    int i = 0;
    if (e.trits) {
        while (i < n) {
            uint32_t m[5] = {0}, T = 0, C, t[5];
            int cnt = n - i < 5 ? n - i : 5;
            int rd = tex_astc_test_full_bise ? 5 : cnt;
            m[0] = ar_get(r, e.bits);
            T = ar_get(r, 2);
            if (rd > 1) { m[1] = ar_get(r, e.bits); T |= ar_get(r, 2) << 2; }
            if (rd > 2) { m[2] = ar_get(r, e.bits); T |= ar_get(r, 1) << 4; }
            if (rd > 3) { m[3] = ar_get(r, e.bits); T |= ar_get(r, 2) << 5; }
            if (rd > 4) { m[4] = ar_get(r, e.bits); T |= ar_get(r, 1) << 7; }
            if (((T >> 2) & 7) == 7) {
                C = (((T >> 5) & 7) << 2) | (T & 3);
                t[4] = t[3] = 2;
            } else {
                C = T & 0x1F;
                if (((T >> 5) & 3) == 3) { t[4] = 2; t[3] = (T >> 7) & 1; }
                else { t[4] = (T >> 7) & 1; t[3] = (T >> 5) & 3; }
            }
            if ((C & 3) == 3) {
                t[2] = 2; t[1] = (C >> 4) & 1;
                t[0] = (((C >> 3) & 1) << 1) | (((C >> 2) & 1) & ~((C >> 3) & 1));
            } else if (((C >> 2) & 3) == 3) {
                t[2] = 2; t[1] = 2; t[0] = C & 3;
            } else {
                t[2] = (C >> 4) & 1; t[1] = (C >> 2) & 3;
                t[0] = (((C >> 1) & 1) << 1) | ((C & 1) & ~((C >> 1) & 1));
            }
            for (int k = 0; k < cnt; k++, i++) { out_m[i] = (uint8_t)m[k]; out_tq[i] = (uint8_t)t[k]; }
        }
    } else if (e.quints) {
        while (i < n) {
            uint32_t m[3] = {0}, Q = 0, C, q[3];
            int cnt = n - i < 3 ? n - i : 3;
            int rd = tex_astc_test_full_bise ? 3 : cnt;
            m[0] = ar_get(r, e.bits);
            Q = ar_get(r, 3);
            if (rd > 1) { m[1] = ar_get(r, e.bits); Q |= ar_get(r, 2) << 3; }
            if (rd > 2) { m[2] = ar_get(r, e.bits); Q |= ar_get(r, 2) << 5; }
            if (((Q >> 1) & 3) == 3 && ((Q >> 5) & 3) == 0) {
                q[0] = q[1] = 4;
                q[2] = ((Q & 1) << 2) | ((((Q >> 4) & 1) & ~(Q & 1)) << 1) | (((Q >> 3) & 1) & ~(Q & 1));
            } else {
                if (((Q >> 1) & 3) == 3) { q[2] = 4; C = (((Q >> 3) & 3) << 3) | ((~(Q >> 5) & 3) << 1) | (Q & 1); }
                else { q[2] = (Q >> 5) & 3; C = Q & 0x1F; }
                if ((C & 7) == 5) { q[1] = 4; q[0] = (C >> 3) & 3; }
                else { q[1] = (C >> 3) & 3; q[0] = C & 7; }
            }
            for (int k = 0; k < cnt; k++, i++) { out_m[i] = (uint8_t)m[k]; out_tq[i] = (uint8_t)q[k]; }
        }
    } else {
        for (; i < n; i++) { out_m[i] = (uint8_t)ar_get(r, e.bits); out_tq[i] = 0; }
    }
}

static inline int rep8(int v, int b) {
    int r = v << (8 - b);
    switch (b) {
    case 1: return v ? 255 : 0;
    case 2: return r | (r >> 2) | (r >> 4) | (r >> 6);
    case 3: return r | (r >> 3) | (r >> 6);
    default: return r | (r >> b);
    }
}

int astc_unquant_color(AstcEnc e, int m, int tq) {
    int A = (m & 1) ? 0x1FF : 0, B = 0, C = 0, T;
    if (!e.trits && !e.quints) return e.bits ? rep8(m, e.bits) : 0;
    if (e.trits) {
        switch (e.bits) {
        case 0: return (int[3]){0, 128, 255}[tq];
        case 1: C = 204; break;
        case 2: { int b = (m >> 1) & 1; C = 93; B = (b << 8) | (b << 4) | (b << 2) | (b << 1); } break;
        case 3: { int cb = (m >> 1) & 3; C = 44; B = (cb << 7) | (cb << 2) | cb; } break;
        case 4: { int d = (m >> 1) & 7; C = 22; B = (d << 6) | d; } break;
        case 5: { int d = (m >> 1) & 15; C = 11; B = (d << 5) | (d >> 2); } break;
        case 6: { int d = (m >> 1) & 31; C = 5; B = (d << 4) | (d >> 4); } break;
        default: return 0;
        }
    } else {
        switch (e.bits) {
        case 0: return (int[5]){0, 64, 128, 192, 255}[tq];
        case 1: C = 113; break;
        case 2: { int b = (m >> 1) & 1; C = 54; B = (b << 8) | (b << 3) | (b << 2); } break;
        case 3: { int cb = (m >> 1) & 3; C = 26; B = (cb << 7) | (cb << 1) | (cb >> 1); } break;
        case 4: { int d = (m >> 1) & 7; C = 13; B = (d << 6) | (d >> 1); } break;
        case 5: { int d = (m >> 1) & 15; C = 6; B = (d << 5) | (d >> 3); } break;
        default: return 0;
        }
    }
    T = tq * C + B;
    T ^= A;
    T = (A & 0x80) | (T >> 2);
    return T;
}

int astc_unquant_weight(AstcEnc e, int m, int tq) {
    int A = (m & 1) ? 0x7F : 0, B = 0, C = 0, T;
    if (!e.trits && !e.quints) {
        int b = e.bits, v = m << (6 - b);
        switch (b) {
        case 1: T = m ? 63 : 0; break;
        case 2: T = v | (v >> 2) | (v >> 4); break;
        case 3: T = v | (v >> 3); break;
        case 4: T = v | (v >> 4); break;
        case 5: T = v | (v >> 5); break;
        default: T = 0; break;
        }
    } else if (e.trits) {
        switch (e.bits) {
        case 0: T = (int[3]){0, 32, 63}[tq]; return T > 32 ? T + 1 : T;
        case 1: C = 50; break;
        case 2: { int b = (m >> 1) & 1; C = 23; B = (b << 6) | (b << 2) | b; } break;
        case 3: { int cb = (m >> 1) & 3; C = 11; B = (cb << 5) | cb; } break;
        default: return 0;
        }
        T = tq * C + B;
        T ^= A;
        T = (A & 0x20) | (T >> 2);
    } else {
        switch (e.bits) {
        case 0: T = (int[5]){0, 16, 32, 47, 63}[tq]; return T > 32 ? T + 1 : T;
        case 1: C = 28; break;
        case 2: { int b = (m >> 1) & 1; C = 13; B = (b << 6) | (b << 1); } break;
        default: return 0;
        }
        T = tq * C + B;
        T ^= A;
        T = (A & 0x20) | (T >> 2);
    }
    return T > 32 ? T + 1 : T;
}

static uint32_t astc_hash52(uint32_t p) {
    p ^= p >> 15; p -= p << 17; p += p << 7; p += p << 4; p ^= p >> 5;
    p += p << 16; p ^= p >> 7; p ^= p >> 3; p ^= p << 6; p ^= p >> 17;      /* "^= << 6" as ARM's reference: "+=" moved
                                                                                * multi-partition boundaries (blocky alpha edges) */
    return p;
}

void astc_partition_setup(AstcPart *P, int seed, int count, int small_block) {
    P->count = count;
    P->shift = small_block ? 1 : 0;
    if (count == 1) return;
    seed += (count - 1) * 1024;
    uint32_t rnum = astc_hash52((uint32_t)seed);
    int s1 = rnum & 15, s2 = (rnum >> 4) & 15, s3 = (rnum >> 8) & 15, s4 = (rnum >> 12) & 15;
    int s5 = (rnum >> 16) & 15, s6 = (rnum >> 20) & 15, s7 = (rnum >> 24) & 15, s8 = (rnum >> 28) & 15;
    s1 *= s1; s2 *= s2; s3 *= s3; s4 *= s4; s5 *= s5; s6 *= s6; s7 *= s7; s8 *= s8;
    int sh1 = (seed & 1) ? ((seed & 2) ? 4 : 5) : (count == 3 ? 6 : 5);
    int sh2 = (seed & 1) ? (count == 3 ? 6 : 5) : ((seed & 2) ? 4 : 5);
    P->kx[0] = s1 >> sh1; P->ky[0] = s2 >> sh2; P->kx[1] = s3 >> sh1; P->ky[1] = s4 >> sh2;
    P->kx[2] = s5 >> sh1; P->ky[2] = s6 >> sh2; P->kx[3] = s7 >> sh1; P->ky[3] = s8 >> sh2;
    P->add[0] = (int)(rnum >> 14); P->add[1] = (int)(rnum >> 10);
    P->add[2] = (int)(rnum >> 6);  P->add[3] = (int)(rnum >> 2);
}

int astc_partition_of(const AstcPart *P, int x, int y) {
    if (P->count == 1) return 0;
    x <<= P->shift; y <<= P->shift;
    int a = (P->kx[0] * x + P->ky[0] * y + P->add[0]) & 0x3F;
    int b = (P->kx[1] * x + P->ky[1] * y + P->add[1]) & 0x3F;
    int c = P->count < 3 ? 0 : (P->kx[2] * x + P->ky[2] * y + P->add[2]) & 0x3F;
    int d = P->count < 4 ? 0 : (P->kx[3] * x + P->ky[3] * y + P->add[3]) & 0x3F;
    if (a >= b && a >= c && a >= d) return 0;
    if (b >= c && b >= d) return 1;
    if (c >= d) return 2;
    return 3;
}

int tex_astc_partition_reference(int seed, int x, int y, int count, int small_block) {
    AstcPart P;
    astc_partition_setup(&P, seed, count, small_block);
    return astc_partition_of(&P, x, y);
}
