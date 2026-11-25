// CerezaPC cvk — ASTC color endpoint modes (astc_endpoints and the HDR helpers of tex_astc.c), included by astc.comp.
// e0 / e1: the endpoints of each partition; the return value: 0 LDR, 1 HDR color with LDR alpha, 3 HDR color and alpha.

ivec4 e0[4], e1[4];

int clamp255(int v) { return clamp(v, 0, 255); }
int clamp12(int v) { return clamp(v, 0, 0xFFF); }
int sext(int v, int bits) { return (v << (32 - bits)) >> (32 - bits); }

// bit_transfer_signed(&a, &b): returns (a, b)
ivec2 bts(int a, int b) {
    b >>= 1;
    b |= a & 0x80;
    a >>= 1;
    a &= 0x3F;
    if ((a & 0x20) != 0) a -= 0x40;
    return ivec2(a, b);
}

ivec4 blue_contract(ivec4 e) {
    e.x = (e.x + e.z) >> 1;
    e.y = (e.y + e.z) >> 1;
    return e;
}

void hdr_rgbo(int v0, int v1, int v2, int v3, out ivec3 o0, out ivec3 o1) {
    int modeval = ((v0 & 0xC0) >> 6) | ((v1 & 0x80) >> 5) | ((v2 & 0x80) >> 4);
    int majcomp = (modeval & 0xC) != 0xC ? modeval >> 2 : (modeval != 0xF ? modeval & 3 : 0);
    int mode = (modeval & 0xC) != 0xC ? modeval & 3 : (modeval != 0xF ? 4 : 5);
    int red = v0 & 0x3F, green = v1 & 0x1F, blue = v2 & 0x1F, scale = v3 & 0x1F;
    int x0 = (v1 >> 6) & 1, x1 = (v1 >> 5) & 1, x2 = (v2 >> 6) & 1, x3 = (v2 >> 5) & 1;
    int x4 = (v3 >> 7) & 1, x5 = (v3 >> 6) & 1, x6 = (v3 >> 5) & 1, ohm = 1 << mode;
    if ((ohm & 0x30) != 0) green |= x0 << 6;
    if ((ohm & 0x3A) != 0) green |= x1 << 5;
    if ((ohm & 0x30) != 0) blue |= x2 << 6;
    if ((ohm & 0x3A) != 0) blue |= x3 << 5;
    if ((ohm & 0x3D) != 0) scale |= x6 << 5;
    if ((ohm & 0x2D) != 0) scale |= x5 << 6;
    if ((ohm & 0x04) != 0) scale |= x4 << 7;
    if ((ohm & 0x3B) != 0) red |= x4 << 6;
    if ((ohm & 0x04) != 0) red |= x3 << 6;
    if ((ohm & 0x10) != 0) red |= x5 << 7;
    if ((ohm & 0x0F) != 0) red |= x2 << 7;
    if ((ohm & 0x05) != 0) red |= x1 << 8;
    if ((ohm & 0x0A) != 0) red |= x0 << 8;
    if ((ohm & 0x05) != 0) red |= x0 << 9;
    if ((ohm & 0x02) != 0) red |= x6 << 9;
    if ((ohm & 0x01) != 0) red |= x3 << 10;
    if ((ohm & 0x02) != 0) red |= x5 << 10;
    int sh = mode == 0 ? 1 : mode;                // {1, 1, 2, 3, 4, 5}
    red <<= sh;
    green <<= sh;
    blue <<= sh;
    scale <<= sh;
    if (mode != 5) {
        green = red - green;
        blue = red - blue;
    }
    if (majcomp == 1) {
        int t = red; red = green; green = t;
    } else if (majcomp == 2) {
        int t = red; red = blue; blue = t;
    }
    o1 = ivec3(clamp12(red), clamp12(green), clamp12(blue));
    o0 = ivec3(clamp12(red - scale), clamp12(green - scale), clamp12(blue - scale));
}

void hdr_rgb(int v0, int v1, int v2, int v3, int v4, int v5, out ivec3 o0, out ivec3 o1) {
    int modeval = ((v1 & 0x80) >> 7) | ((v2 & 0x80) >> 6) | ((v3 & 0x80) >> 5);
    int majcomp = ((v4 & 0x80) >> 7) | ((v5 & 0x80) >> 6);
    if (majcomp == 3) {
        o0 = ivec3(v0 << 4, v2 << 4, (v4 & 0x7F) << 5);
        o1 = ivec3(v1 << 4, v3 << 4, (v5 & 0x7F) << 5);
        return;
    }
    const int dbits[8] = int[](7, 6, 7, 6, 5, 6, 5, 6);
    int a = v0 | ((v1 & 0x40) << 2), b0 = v2 & 0x3F, b1 = v3 & 0x3F, c = v1 & 0x3F, d0 = v4 & 0x1F, d1 = v5 & 0x1F;
    int x0 = (v2 >> 6) & 1, x1 = (v3 >> 6) & 1, x2 = (v4 >> 6) & 1, x3 = (v5 >> 6) & 1;
    int x4 = (v4 >> 5) & 1, x5 = (v5 >> 5) & 1, ohm = 1 << modeval;
    if ((ohm & 0xA4) != 0) a |= x0 << 9;
    if ((ohm & 0x08) != 0) a |= x2 << 9;
    if ((ohm & 0x50) != 0) a |= x4 << 9;
    if ((ohm & 0x50) != 0) a |= x5 << 10;
    if ((ohm & 0xA0) != 0) a |= x1 << 10;
    if ((ohm & 0xC0) != 0) a |= x2 << 11;
    if ((ohm & 0x04) != 0) c |= x1 << 6;
    if ((ohm & 0xE8) != 0) c |= x3 << 6;
    if ((ohm & 0x20) != 0) c |= x2 << 7;
    if ((ohm & 0x5B) != 0) b0 |= x0 << 6;
    if ((ohm & 0x5B) != 0) b1 |= x1 << 6;
    if ((ohm & 0x12) != 0) b0 |= x2 << 7;
    if ((ohm & 0x12) != 0) b1 |= x3 << 7;
    if ((ohm & 0xAF) != 0) {
        d0 |= x4 << 5;
        d1 |= x5 << 5;
    }
    if ((ohm & 0x05) != 0) {
        d0 |= x2 << 6;
        d1 |= x3 << 6;
    }
    d0 = sext(d0, dbits[modeval]);
    d1 = sext(d1, dbits[modeval]);
    int sh = (modeval >> 1) ^ 3;
    a <<= sh; b0 <<= sh; b1 <<= sh; c <<= sh; d0 <<= sh; d1 <<= sh;
    ivec3 q0 = ivec3(clamp12(a - c), clamp12(a - b0 - c - d0), clamp12(a - b1 - c - d1));
    ivec3 q1 = ivec3(clamp12(a), clamp12(a - b0), clamp12(a - b1));
    if (majcomp == 1) {
        q0 = q0.yxz;
        q1 = q1.yxz;
    } else if (majcomp == 2) {
        q0 = q0.zyx;
        q1 = q1.zyx;
    }
    o0 = q0;
    o1 = q1;
}

ivec2 hdr_alpha(int v6, int v7) {
    int sel = ((v6 >> 7) & 1) | ((v7 >> 6) & 2);
    v6 &= 0x7F;
    v7 &= 0x7F;
    if (sel == 3) return ivec2(v6 << 5, v7 << 5);
    v6 |= (v7 << (sel + 1)) & 0x780;
    v7 &= 0x3F >> sel;
    v7 ^= 32 >> sel;
    v7 -= 32 >> sel;
    v6 <<= 4 - sel;
    v7 <<= 4 - sel;
    v7 += v6;
    return ivec2(v6, clamp12(v7));
}

// v: the partition's values in cv[at ..]
int endpoints(int cem, int cv[18], int at, int p) {
    int v0 = cv[at], v1 = cv[at + 1], v2 = cv[min(at + 2, 17)], v3 = cv[min(at + 3, 17)];
    int v4 = cv[min(at + 4, 17)], v5 = cv[min(at + 5, 17)], v6 = cv[min(at + 6, 17)], v7 = cv[min(at + 7, 17)];
    ivec3 o0, o1;
    if (cem == 2) {
        int y0 = v1 >= v0 ? v0 << 4 : (v1 << 4) + 8;
        int y1 = v1 >= v0 ? v1 << 4 : (v0 << 4) - 8;
        e0[p] = ivec4(y0, y0, y0, 0x780);
        e1[p] = ivec4(y1, y1, y1, 0x780);
        return 3;
    }
    if (cem == 3) {
        int y0 = (v0 & 0x80) != 0 ? (((v1 & 0xE0) << 4) | ((v0 & 0x7F) << 2)) : (((v1 & 0xF0) << 4) | ((v0 & 0x7F) << 1));
        int d = (v0 & 0x80) != 0 ? (v1 & 0x1F) << 2 : (v1 & 0x0F) << 1;
        int y1 = clamp12(y0 + d);
        e0[p] = ivec4(y0, y0, y0, 0x780);
        e1[p] = ivec4(y1, y1, y1, 0x780);
        return 3;
    }
    if (cem == 7) {
        hdr_rgbo(v0, v1, v2, v3, o0, o1);
        e0[p] = ivec4(o0, 0x780);
        e1[p] = ivec4(o1, 0x780);
        return 3;
    }
    if (cem == 11 || cem == 14 || cem == 15) {
        hdr_rgb(v0, v1, v2, v3, v4, v5, o0, o1);
        ivec2 al = cem == 11 ? ivec2(0x780) : cem == 14 ? ivec2(v6, v7) : hdr_alpha(v6, v7);
        e0[p] = ivec4(o0, al.x);
        e1[p] = ivec4(o1, al.y);
        return cem == 14 ? 1 : 3;
    }
    if (cem == 0) {
        e0[p] = ivec4(v0, v0, v0, 255);
        e1[p] = ivec4(v1, v1, v1, 255);
    } else if (cem == 1) {
        int l0 = (v0 >> 2) | (v1 & 0xC0), l1 = min(l0 + (v1 & 0x3F), 255);
        e0[p] = ivec4(l0, l0, l0, 255);
        e1[p] = ivec4(l1, l1, l1, 255);
    } else if (cem == 4) {
        e0[p] = ivec4(v0, v0, v0, v2);
        e1[p] = ivec4(v1, v1, v1, v3);
    } else if (cem == 5) {
        ivec2 a = bts(v1, v0), b = bts(v3, v2);        // a = (a1, a0), b = (a3, a2)
        int l0 = clamp255(a.y), l1 = clamp255(a.y + a.x);
        e0[p] = ivec4(l0, l0, l0, clamp255(b.y));
        e1[p] = ivec4(l1, l1, l1, clamp255(b.y + b.x));
    } else if (cem == 6 || cem == 10) {
        e0[p] = ivec4(v0 * v3 >> 8, v1 * v3 >> 8, v2 * v3 >> 8, cem == 6 ? 255 : v4);
        e1[p] = ivec4(v0, v1, v2, cem == 6 ? 255 : v5);
    } else if (cem == 8 || cem == 12) {
        int a0 = cem == 8 ? 255 : v6, a1 = cem == 8 ? 255 : v7;
        if (v1 + v3 + v5 >= v0 + v2 + v4) {
            e0[p] = ivec4(v0, v2, v4, a0);
            e1[p] = ivec4(v1, v3, v5, a1);
        } else {
            e0[p] = blue_contract(ivec4(v1, v3, v5, a1));
            e1[p] = blue_contract(ivec4(v0, v2, v4, a0));
        }
    } else if (cem == 9 || cem == 13) {
        ivec2 r = bts(v1, v0), g = bts(v3, v2), b = bts(v5, v4), a = bts(v7, v6);
        bool alpha = cem == 13;
        ivec4 lo = ivec4(r.y, g.y, b.y, alpha ? a.y : 255), hi = ivec4(r.y + r.x, g.y + g.x, b.y + b.x, alpha ? a.y + a.x : 255);
        if (r.x + g.x + b.x >= 0) {
            e0[p] = lo;
            e1[p] = hi;
        } else {
            e0[p] = blue_contract(hi);
            e1[p] = blue_contract(lo);
        }
        e0[p] = clamp(e0[p], 0, 255);
        e1[p] = clamp(e1[p], 0, 255);
    }
    return 0;
}
