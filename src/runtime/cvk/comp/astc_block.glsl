// CerezaPC cvk — one ASTC block (astc_block of tex_astc.c), included last by astc.comp.

uint pack4(int r, int g, int b, int a) {
    return uint(r & 255) | (uint(g & 255) << 8) | (uint(b & 255) << 16) | (uint(a & 255) << 24);
}

int half_to_u8(int hbits) {
    precise float f = unpackHalf2x16(uint(hbits)).x;
    return f <= 0.0 ? 0 : f >= 1.0 ? 255 : int(f * 255.0 + 0.5);
}

int lns_to_u8(int c) {
    int E = (c & 0xF800) >> 11, m = c & 0x7FF;
    int mt = m < 512 ? 3 * m : m < 1536 ? 4 * m - 512 : 5 * m - 2048;
    return half_to_u8(min((E << 10) + (mt >> 3), 0x7BFF));
}

// the block's mode: grid size, dual plane, weight level; false for a reserved mode
bool block_mode(uint mode, out int gw, out int gh, out bool dual, out int wlevel) {
    gw = 0;
    gh = 0;
    dual = false;
    wlevel = 0;
    if ((mode & 0xFu) == 0u || ((mode & 3u) == 0u && (mode & 0x1C0u) == 0x1C0u)) return false;
    int lay;
    if ((mode & 3u) != 0u) {
        if ((mode & 8u) != 0u) lay = (mode & 4u) != 0u ? ((mode & 0x100u) != 0u ? 4 : 3) : 2;
        else lay = (mode & 4u) != 0u ? 1 : 0;
    } else {
        if ((mode & 0x100u) != 0u) lay = (mode & 0x80u) != 0u ? ((mode & 0x20u) != 0u ? 8 : 7) : 9;
        else lay = (mode & 0x80u) != 0u ? 6 : 5;
    }
    int R = int((mode >> 4) & 1u);
    R |= lay < 5 ? int(mode & 3u) << 1 : int(mode & 0xCu) >> 1;
    int A = int(mode >> 5) & 3, B = int(mode >> 7) & 3;
    if (lay == 0) { gw = B + 4; gh = A + 2; }
    else if (lay == 1) { gw = B + 8; gh = A + 2; }
    else if (lay == 2) { gw = A + 2; gh = B + 8; }
    else if (lay == 3) { gw = A + 2; gh = (B & 1) + 6; }
    else if (lay == 4) { gw = (B & 1) + 2; gh = A + 2; }
    else if (lay == 5) { gw = 12; gh = A + 2; }
    else if (lay == 6) { gw = A + 2; gh = 12; }
    else if (lay == 7) { gw = 6; gh = 10; }
    else if (lay == 8) { gw = 10; gh = 6; }
    else { gw = A + 6; gh = int((mode >> 9) & 3u) + 6; }
    dual = lay != 9 && (mode & 0x400u) != 0u;
    bool high = lay != 9 && (mode & 0x200u) != 0u;
    const int lo[6] = int[](2, 3, 4, 5, 6, 8), hi[6] = int[](10, 12, 16, 20, 24, 32);
    wlevel = high ? hi[R - 2] : lo[R - 2];
    return true;
}

void void_extent(uvec4 blk, uint mode) {
    rd_init(blk, 0, 11, 128);
    if ((mode & 0x400u) == 0u || rd_get(1) == 0u) {
        fill(0u);
        return;
    }
    rd_get(13); rd_get(13); rd_get(13); rd_get(13);
    int c[4];
    for (int i = 0; i < 4; i++) {
        int v = int(rd_get(16));
        c[i] = ((mode >> 9) & 1u) != 0u ? half_to_u8(v) : v >> 8;
    }
    fill(pack4(c[0], c[1], c[2], c[3]));
}

void decode(uvec4 blk) {
    int ibw = int(bw), ibh = int(bh);
    rd_init(blk, 0, 0, 128);
    uint mode = rd_get(11);
    if ((mode & 0x1FFu) == 0x1FCu) {
        void_extent(blk, mode);
        return;
    }
    int gw, gh, wlevel;
    bool dual;
    if (!block_mode(mode, gw, gh, dual, wlevel) || gw > ibw || gh > ibh) {
        fill(0u);
        return;
    }
    int nweights = gw * gh * (dual ? 2 : 1);
    ivec3 wenc = astc_enc(wlevel);
    int wbits = bit_cost(wenc, nweights);
    int nparts = int(rd_get(2)) + 1;
    if (nweights > 64 || wbits < 24 || wbits > 96 || (nparts == 4 && dual)) {
        fill(0u);
        return;
    }
    int cem[4] = int[](0, 0, 0, 0), part_index = 0, base_cem = 0, color_start, extra = 0, ccs = 0;
    if (nparts == 1) {
        cem[0] = int(rd_get(4));
        color_start = 17;
    } else {
        part_index = int(rd_get(10));
        base_cem = int(rd_get(6));
        color_start = 29;
    }
    if (nparts > 1 && (base_cem & 3) != 0) extra = 3 * nparts - 4;
    int color_bits = 128 - wbits - extra - (dual ? 2 : 0) - color_start;
    if (color_bits < 0) {
        fill(0u);
        return;
    }
    if (nparts > 1) {
        rd_init(blk, 0, 128 - wbits - extra, 128);
        if ((base_cem & 3) != 0) {
            int bits = (base_cem | (int(rd_get(extra)) << 6)) >> 2, cls = (base_cem & 3) - 1;
            int C[4], M[4];
            for (int i = 0; i < nparts; i++) { C[i] = bits & 1; bits >>= 1; }
            for (int i = 0; i < nparts; i++) { M[i] = bits & 3; bits >>= 2; }
            for (int i = 0; i < nparts; i++) cem[i] = ((cls + C[i]) << 2) | M[i];
        } else {
            for (int i = 0; i < nparts; i++) cem[i] = base_cem >> 2;
        }
    }
    if (dual) {
        rd_init(blk, 0, 128 - wbits - extra - 2, 128);
        ccs = int(rd_get(2));
    }
    int nvals = 0;
    for (int i = 0; i < nparts; i++) nvals += ((cem[i] >> 2) + 1) * 2;
    if (nvals > 18) {
        fill(0u);
        return;
    }
    ivec3 cenc = ivec3(0);
    int clevel = -1;
    for (int i = 20; i >= 0; i--) {
        ivec3 e = astc_enc(k_levels[i]);
        if (bit_cost(e, nvals) <= color_bits) {
            clevel = i;
            cenc = e;
            break;
        }
    }
    if (clevel < 0) {
        fill(0u);
        return;
    }
    rd_init(blk, color_start, 0, color_bits);
    bise(cenc, nvals, false);
    int cv[18];
    for (int i = 0; i < 18; i++) cv[i] = i < nvals ? vals[i] : 0;
    int hdr[4] = int[](0, 0, 0, 0);
    for (int i = 0, at = 0; i < nparts; i++) {
        hdr[i] = endpoints(cem[i], cv, at, i);
        at += ((cem[i] >> 2) + 1) * 2;
    }
    // the weights are stored backwards from bit 127
    rd_init(uvec4(bitfieldReverse(blk.w), bitfieldReverse(blk.z), bitfieldReverse(blk.y), bitfieldReverse(blk.x)), 0, 0, wbits);
    bise(wenc, nweights, true);
    part_setup(part_index, nparts, ibw * ibh < 31);
    for (int i = 0; i < nparts; i++) {
        for (int p = 0; p < 4; p++) {
            if (((hdr[i] >> (p == 3 ? 1 : 0)) & 1) != 0) {
                e0[i][p] <<= 4;
                e1[i][p] <<= 4;
            } else if (srgb != 0u) {
                e0[i][p] = (e0[i][p] << 8) | 0x80;
                e1[i][p] = (e1[i][p] << 8) | 0x80;
            } else {
                e0[i][p] = (e0[i][p] << 8) | e0[i][p];
                e1[i][p] = (e1[i][p] << 8) | e1[i][p];
            }
        }
    }
    int Ds = (1024 + ibw / 2) / (ibw - 1), Dt = (1024 + ibh / 2) / (ibh - 1);
    int planes = dual ? 2 : 1;
    for (int y = 0; y < ibh; y++) {
        for (int x = 0; x < ibw; x++) {
            int gs = (Ds * x * (gw - 1) + 32) >> 6, gt = (Dt * y * (gh - 1) + 32) >> 6;
            int js = gs >> 4, fs = gs & 15, jt = gt >> 4, ft = gt & 15;
            int w11 = (fs * ft + 8) >> 4, w10 = ft - w11, w01 = fs - w11, w00 = 16 - fs - ft + w11;
            int v0 = js + jt * gw, wt[2];
            for (int p = 0; p < planes; p++) {
                int p00 = vals[v0 * planes + p];
                int p01 = js + 1 < gw ? vals[(v0 + 1) * planes + p] : 0;
                int p10 = jt + 1 < gh ? vals[(v0 + gw) * planes + p] : 0;
                int p11 = js + 1 < gw && jt + 1 < gh ? vals[(v0 + gw + 1) * planes + p] : 0;
                wt[p] = (p00 * w00 + p01 * w01 + p10 * w10 + p11 * w11 + 8) >> 4;
            }
            if (!dual) wt[1] = wt[0];
            int part = part_of(x, y), c4[4];
            for (int c = 0; c < 4; c++) {
                int wgt = dual && c == ccs ? wt[1] : wt[0];
                int v = (e0[part][c] * (64 - wgt) + e1[part][c] * wgt + 32) >> 6;
                if (((hdr[part] >> (c == 3 ? 1 : 0)) & 1) != 0) c4[c] = lns_to_u8(v);
                else c4[c] = srgb != 0u ? v >> 8 : v == 65535 ? 255 : (v * 255 + 32768) >> 16;
            }
            put_texel(x, y, pack4(c4[0], c4[1], c4[2], c4[3]));
        }
    }
}

void main() {
    uvec2 b = gl_GlobalInvocationID.xy;
    if (b.x >= wb || b.y >= hb) return;
    uint at = in_off + (b.y * wb + b.x) * 4u;
    px_x0 = b.x * bw;
    px_y0 = b.y * bh;
    decode(uvec4(src[at], src[at + 1u], src[at + 2u], src[at + 3u]));
}
