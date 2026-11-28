#include "mx_internal.h"

static int emit_half(Mx *e, int op, uint64_t i) {
    switch (op) {
    case MXOP_HADD2_reg:
    case MXOP_HADD2_cbuf:
    case MXOP_HADD2_imm:
    case MXOP_HADD2_32I: {
        const char *ha, *hb;
        unsigned merge = MXB(i, 49, 2);
        int sat;
        if (op == MXOP_HADD2_32I) {
            ha = mx_HX(e, A8, MXB(i, 53, 2), 0, (int)MXB(i, 56, 1));
            hb = mx_HX(e, mx_I32(e, i), 0, 0, 0);
            merge = 0;
            sat = (int)MXB(i, 52, 1);
        } else {
            ha = mx_HX(e, A8, MXB(i, 47, 2), (int)MXB(i, 44, 1), (int)MXB(i, 43, 1));
            if (op == MXOP_HADD2_reg) {
                hb = mx_HX(e, R20, MXB(i, 28, 2), (int)MXB(i, 30, 1), (int)MXB(i, 31, 1));
                sat = (int)MXB(i, 32, 1);
            } else if (op == MXOP_HADD2_cbuf) {
                hb = mx_HX(e, mx_CB(e, i), 1, (int)MXB(i, 54, 1), (int)MXB(i, 56, 1));
                sat = (int)MXB(i, 52, 1);
            } else {
                hb = mx_S(e, "unpackHalf2x16(0x%08xu)", (MXB(i, 20, 9) << 6) | (MXB(i, 29, 1) << 15) | (MXB(i, 30, 9) << 22) | (MXB(i, 56, 1) << 31));
                sat = (int)MXB(i, 52, 1);
            }
        }
        mx_hres(e, i, mx_S(e, "%s + %s", ha, hb), sat, merge, 0, NULL, NULL, NULL);
        break;
    }
    case MXOP_HMUL2_reg:
    case MXOP_HMUL2_cbuf:
    case MXOP_HMUL2_imm:
    case MXOP_HMUL2_32I: {
        const char *ha, *hb;
        unsigned merge = MXB(i, 49, 2), prec = MXB(i, 39, 2);
        int sat;
        if (op == MXOP_HMUL2_32I) {
            ha = mx_HX(e, A8, MXB(i, 53, 2), 0, 0);
            hb = mx_HX(e, mx_I32(e, i), 0, 0, 0);
            merge = 0;
            sat = (int)MXB(i, 52, 1);
            prec = MXB(i, 55, 2);
        } else if (op == MXOP_HMUL2_reg) {
            ha = mx_HX(e, A8, MXB(i, 47, 2), (int)MXB(i, 44, 1), 0);
            hb = mx_HX(e, R20, MXB(i, 28, 2), (int)MXB(i, 30, 1), (int)MXB(i, 31, 1));
            sat = (int)MXB(i, 32, 1);
        } else if (op == MXOP_HMUL2_cbuf) {
            ha = mx_HX(e, A8, MXB(i, 47, 2), (int)MXB(i, 44, 1), (int)MXB(i, 43, 1));
            hb = mx_HX(e, mx_CB(e, i), 1, (int)MXB(i, 54, 1), 0);
            sat = (int)MXB(i, 52, 1);
        } else {
            ha = mx_HX(e, A8, MXB(i, 47, 2), (int)MXB(i, 44, 1), (int)MXB(i, 43, 1));
            hb = mx_S(e, "unpackHalf2x16(0x%08xu)", (MXB(i, 20, 9) << 6) | (MXB(i, 29, 1) << 15) | (MXB(i, 30, 9) << 22) | (MXB(i, 56, 1) << 31));
            sat = (int)MXB(i, 52, 1);
        }
        mx_emit(e, "vec2 ma = %s, mb = %s; ", ha, hb);
        mx_hres(e, i, "ma * mb", sat, merge, prec == 2, "ma", "mb", "vec2(0.0)");
        break;
    }
    case MXOP_HFMA2_reg:
    case MXOP_HFMA2_rc:
    case MXOP_HFMA2_cr:
    case MXOP_HFMA2_imm:
    case MXOP_HFMA2_32I: {
        const char *ha, *hb, *hc;
        unsigned merge = MXB(i, 49, 2), prec;
        int sat;
        ha = mx_HX(e, A8, op == MXOP_HFMA2_32I ? MXB(i, 53, 2) : MXB(i, 47, 2), 0, 0);
        switch (op) {
        case MXOP_HFMA2_reg:
            hb = mx_HX(e, R20, MXB(i, 28, 2), 0, (int)MXB(i, 31, 1));
            hc = mx_HX(e, R39, MXB(i, 35, 2), 0, (int)MXB(i, 30, 1));
            sat = (int)MXB(i, 32, 1); prec = MXB(i, 37, 2); break;
        case MXOP_HFMA2_rc:
            hb = mx_HX(e, R39, MXB(i, 53, 2), 0, (int)MXB(i, 56, 1));
            hc = mx_HX(e, mx_CB(e, i), 1, 0, (int)MXB(i, 51, 1));
            sat = (int)MXB(i, 52, 1); prec = MXB(i, 57, 2); break;
        case MXOP_HFMA2_cr:
            hb = mx_HX(e, mx_CB(e, i), 1, 0, (int)MXB(i, 56, 1));
            hc = mx_HX(e, R39, MXB(i, 53, 2), 0, (int)MXB(i, 51, 1));
            sat = (int)MXB(i, 52, 1); prec = MXB(i, 57, 2); break;
        case MXOP_HFMA2_imm:
            hb = mx_S(e, "unpackHalf2x16(0x%08xu)", (MXB(i, 20, 9) << 6) | (MXB(i, 29, 1) << 15) | (MXB(i, 30, 9) << 22) | (MXB(i, 56, 1) << 31));
            hc = mx_HX(e, R39, MXB(i, 53, 2), 0, (int)MXB(i, 51, 1));
            sat = (int)MXB(i, 52, 1); prec = MXB(i, 57, 2); break;
        default:
            hb = mx_HX(e, mx_I32(e, i), 0, 0, 0);
            hc = mx_HX(e, mx_X(e, MXB(i, 0, 8)), 0, 0, (int)MXB(i, 52, 1));
            sat = 0; prec = MXB(i, 55, 2); merge = 0; break;
        }
        mx_emit(e, "vec2 ma = %s, mb = %s, mc = %s; ", ha, hb, hc);
        mx_hres(e, i, "fma(ma, mb, mc)", sat, merge, prec == 2, "ma", "mb", "mc");
        break;
    }
    case MXOP_HSET2_reg:
    case MXOP_HSET2_cbuf:
    case MXOP_HSET2_imm: {
        const char *ha = mx_HX(e, A8, MXB(i, 47, 2), (int)MXB(i, 44, 1), (int)MXB(i, 43, 1)), *hb;
        unsigned cmp, bf;
        if (op == MXOP_HSET2_reg) { hb = mx_HX(e, R20, MXB(i, 28, 2), (int)MXB(i, 30, 1), (int)MXB(i, 31, 1)); cmp = MXB(i, 35, 4); bf = MXB(i, 49, 1); }
        else if (op == MXOP_HSET2_cbuf) { hb = mx_HX(e, mx_CB(e, i), 1, 0, (int)MXB(i, 56, 1)); cmp = MXB(i, 49, 4); bf = MXB(i, 53, 1); }
        else { hb = mx_S(e, "unpackHalf2x16(0x%08xu)", (MXB(i, 20, 9) << 6) | (MXB(i, 29, 1) << 15) | (MXB(i, 30, 9) << 22) | (MXB(i, 56, 1) << 31)); cmp = MXB(i, 49, 4); bf = MXB(i, 53, 1); }
        const char *bp = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "vec2 ha = %s, hb = %s; %s = (%s ? %s : 0u) | (%s ? %s : 0u);", ha, hb, DST,
                mx_BOP(e, mx_FCMP(e, cmp, "ha.x", "hb.x"), bp, MXB(i, 45, 2)), bf ? "0x3c00u" : "0xffffu",
                mx_BOP(e, mx_FCMP(e, cmp, "ha.y", "hb.y"), bp, MXB(i, 45, 2)), bf ? "0x3c000000u" : "0xffff0000u");
        break;
    }
    case MXOP_HSETP2_reg:
    case MXOP_HSETP2_cbuf:
    case MXOP_HSETP2_imm: {
        const char *ha = mx_HX(e, A8, MXB(i, 47, 2), (int)MXB(i, 44, 1), (int)MXB(i, 43, 1)), *hb;
        unsigned cmp, hand;
        if (op == MXOP_HSETP2_reg) { hb = mx_HX(e, R20, MXB(i, 28, 2), (int)MXB(i, 30, 1), (int)MXB(i, 31, 1)); cmp = MXB(i, 35, 4); hand = MXB(i, 49, 1); }
        else if (op == MXOP_HSETP2_cbuf) { hb = mx_HX(e, mx_CB(e, i), 1, (int)MXB(i, 54, 1), (int)MXB(i, 56, 1)); cmp = MXB(i, 49, 4); hand = MXB(i, 53, 1); }
        else { hb = mx_S(e, "unpackHalf2x16(0x%08xu)", (MXB(i, 20, 9) << 6) | (MXB(i, 29, 1) << 15) | (MXB(i, 30, 9) << 22) | (MXB(i, 56, 1) << 31)); cmp = MXB(i, 49, 4); hand = MXB(i, 53, 1); }
        const char *bp = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "vec2 ha = %s, hb = %s; bool bl = %s, bh = %s;", ha, hb,
                mx_BOP(e, mx_FCMP(e, cmp, "ha.x", "hb.x"), bp, MXB(i, 45, 2)),
                mx_BOP(e, mx_FCMP(e, cmp, "ha.y", "hb.y"), bp, MXB(i, 45, 2)));
        if (hand) mx_emit(e, " bool ba = bl && bh; bl = ba; bh = !ba;");
        if (mx_PD(e, MXB(i, 3, 3))) mx_emit(e, " %s = bl;", mx_PD(e, MXB(i, 3, 3)));
        if (mx_PD(e, MXB(i, 0, 3))) mx_emit(e, " %s = bh;", mx_PD(e, MXB(i, 0, 3)));
        break;
    }
    default:
        return 0;
    }
    return 1;
}

int mx_emit_alu(Mx *e, int op, uint64_t i) {
    const char *b, *c;
    switch (op) {
    case MXOP_FADD_reg:
    case MXOP_FADD_cbuf:
    case MXOP_FADD_imm:
        b = op == MXOP_FADD_reg ? R20 : op == MXOP_FADD_cbuf ? mx_CB(e, i) : mx_F20(e, i);
        mx_fres(e, i, mx_S(e, "%s + %s", mx_FN(e, A8, MXB(i, 46, 1), MXB(i, 48, 1)), mx_FN(e, b, MXB(i, 49, 1), MXB(i, 45, 1))), MXB(i, 50, 1), MXB(i, 47, 1));
        break;
    case MXOP_FADD32I:
        mx_fres(e, i, mx_S(e, "%s + %s", mx_FN(e, A8, MXB(i, 54, 1), MXB(i, 56, 1)), mx_FN(e, mx_I32(e, i), MXB(i, 57, 1), MXB(i, 53, 1))), 0, MXB(i, 52, 1));
        break;
    case MXOP_FMUL_reg:
    case MXOP_FMUL_cbuf:
    case MXOP_FMUL_imm:
    case MXOP_FMUL32I: {
        static const char *const scale[8] = {"", " * 0.5", " * 0.25", " * 0.125", " * 8.0", " * 4.0", " * 2.0", ""};
        int is32 = op == MXOP_FMUL32I, fmz = (is32 ? MXB(i, 53, 2) : MXB(i, 44, 2)) == 2, sat = (int)(is32 ? MXB(i, 55, 1) : MXB(i, 50, 1));
        b = op == MXOP_FMUL_reg ? R20 : op == MXOP_FMUL_cbuf ? mx_CB(e, i) : op == MXOP_FMUL_imm ? mx_F20(e, i) : mx_I32(e, i);
        const char *a = mx_S(e, "(F(%s)%s)", A8, is32 ? "" : scale[MXB(i, 41, 3)]), *bb = mx_FN(e, b, 0, is32 ? 0 : (int)MXB(i, 48, 1));
        mx_fres(e, i, mx_fmz_mul(e, a, bb, fmz), sat, (int)(is32 ? MXB(i, 52, 1) : MXB(i, 47, 1)));
        break;
    }
    case MXOP_FFMA_reg:
    case MXOP_FFMA_rc:
    case MXOP_FFMA_cr:
    case MXOP_FFMA_imm:
    case MXOP_FFMA32I: {
        int is32 = op == MXOP_FFMA32I, fmz = MXB(i, 53, 2) == 2, sat = (int)(is32 ? MXB(i, 55, 1) : MXB(i, 50, 1));
        switch (op) {
        case MXOP_FFMA_reg: b = R20; c = R39; break;
        case MXOP_FFMA_rc: b = R39; c = mx_CB(e, i); break;
        case MXOP_FFMA_cr: b = mx_CB(e, i); c = R39; break;
        case MXOP_FFMA_imm: b = mx_F20(e, i); c = R39; break;
        default: b = mx_I32(e, i); c = mx_X(e, MXB(i, 0, 8)); break;
        }
        const char *a = mx_FN(e, A8, 0, is32 ? (int)MXB(i, 56, 1) : 0);
        const char *bb = mx_FN(e, b, 0, is32 ? 0 : (int)MXB(i, 48, 1));
        const char *cc = mx_FN(e, c, 0, (int)(is32 ? MXB(i, 57, 1) : MXB(i, 49, 1)));
        const char *expr = fmz && !sat ? mx_S(e, "((%s == 0.0 || %s == 0.0) ? %s : fma(%s, %s, %s))", a, bb, cc, a, bb, cc)
                                       : mx_S(e, "fma(%s, %s, %s)", a, bb, cc);
        mx_fres(e, i, expr, sat, (int)(is32 ? MXB(i, 52, 1) : MXB(i, 47, 1)));
        break;
    }
    case MXOP_FMNMX_reg:
    case MXOP_FMNMX_cbuf:
    case MXOP_FMNMX_imm: {
        b = op == MXOP_FMNMX_reg ? R20 : op == MXOP_FMNMX_cbuf ? mx_CB(e, i) : mx_F20(e, i);
        const char *fa = mx_FN(e, A8, MXB(i, 46, 1), MXB(i, 48, 1)), *fb = mx_FN(e, b, MXB(i, 49, 1), MXB(i, 45, 1));
        mx_fres(e, i, mx_S(e, "%s ? min(%s, %s) : max(%s, %s)", mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1)), fa, fb, fa, fb), 0, MXB(i, 47, 1));
        break;
    }
    case MXOP_FSET_reg:
    case MXOP_FSET_cbuf:
    case MXOP_FSET_imm: {
        b = op == MXOP_FSET_reg ? R20 : op == MXOP_FSET_cbuf ? mx_CB(e, i) : mx_F20(e, i);
        const char *fa = mx_FN(e, A8, MXB(i, 54, 1), MXB(i, 43, 1)), *fb = mx_FN(e, b, MXB(i, 44, 1), MXB(i, 53, 1));
        mx_emit(e, "uint res = %s ? %s : 0u; %s = res;",
                mx_BOP(e, mx_FCMP(e, MXB(i, 48, 4), fa, fb), mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1)), MXB(i, 45, 2)),
                MXB(i, 52, 1) ? "0x3f800000u" : "0xffffffffu", DST);
        if (MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, " cz = res == 0u; cs = %s; ccf = false; cov = false;", MXB(i, 52, 1) ? "false" : "res != 0u");
        }
        break;
    }
    case MXOP_FSETP_reg:
    case MXOP_FSETP_cbuf:
    case MXOP_FSETP_imm: {
        b = op == MXOP_FSETP_reg ? R20 : op == MXOP_FSETP_cbuf ? mx_CB(e, i) : mx_F20(e, i);
        const char *fa = mx_FN(e, A8, MXB(i, 7, 1), MXB(i, 43, 1)), *fb = mx_FN(e, b, MXB(i, 44, 1), MXB(i, 6, 1));
        const char *bp = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "bool cmp = %s;", mx_FCMP(e, MXB(i, 48, 4), fa, fb));
        if (mx_PD(e, MXB(i, 3, 3))) mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 3, 3)), mx_BOP(e, "cmp", bp, MXB(i, 45, 2)));
        if (mx_PD(e, MXB(i, 0, 3))) mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 0, 3)), mx_BOP(e, "!cmp", bp, MXB(i, 45, 2)));
        break;
    }
    case MXOP_FCMP_reg:
    case MXOP_FCMP_rc:
    case MXOP_FCMP_cr:
    case MXOP_FCMP_imm: {
        const char *sa, *operand;
        switch (op) {
        case MXOP_FCMP_reg: sa = R20; operand = R39; break;
        case MXOP_FCMP_rc: sa = R39; operand = mx_CB(e, i); break;
        case MXOP_FCMP_cr: sa = mx_CB(e, i); operand = R39; break;
        default: sa = mx_F20(e, i); operand = R39; break;
        }
        mx_emit(e, "%s = %s ? %s : %s;", DST, mx_FCMP(e, MXB(i, 48, 4), mx_S(e, "F(%s)", operand), "0.0"), A8, sa);
        break;
    }
    case MXOP_MUFU: {
        static const char *const fn[9] = {"cos(%s)", "sin(%s)", "exp2(%s)", "log2(%s)", "(1.0 / %s)", "inversesqrt(%s)", NULL, NULL, "sqrt(%s)"};
        unsigned o = MXB(i, 20, 4);
        if (o > 8 || !fn[o]) { mx_fail(e, "MUFU", "MUFU operation %u", o); break; }
        mx_fres(e, i, mx_S(e, fn[o], mx_FN(e, A8, MXB(i, 46, 1), MXB(i, 48, 1))), MXB(i, 50, 1), 0);
        break;
    }
    case MXOP_RRO_reg:
    case MXOP_RRO_cbuf:
    case MXOP_RRO_imm:           /* range reduction before MUFU.SIN/COS/EX2: passed through (as suyu) */
        b = op == MXOP_RRO_reg ? R20 : op == MXOP_RRO_cbuf ? mx_CB(e, i) : mx_F20(e, i);
        mx_fres(e, i, mx_FN(e, b, MXB(i, 49, 1), MXB(i, 45, 1)), 0, 0);
        break;
    case MXOP_F2F_reg:
    case MXOP_F2F_cbuf:
    case MXOP_F2F_imm: {
        static const char *const rnd[4] = {"roundEven", "floor", "ceil", "trunc"};
        unsigned dsz = MXB(i, 8, 2), ssz = MXB(i, 10, 2), rop = MXB(i, 39, 4) & 0xb, sel = MXB(i, 41, 1);
        if (dsz == 3 || ssz == 3 || !dsz || !ssz) { mx_fail(e, "F2F.F64", "F2F with sizes %u -> %u", ssz, dsz); break; }
        if (op == MXOP_F2F_imm && ssz == 1) { mx_fail(e, "F2F (imm)", "F2F immediate half"); break; }
        b = op == MXOP_F2F_reg ? R20 : op == MXOP_F2F_cbuf ? mx_CB(e, i) : mx_F20(e, i);
        const char *src = ssz == 1 ? mx_S(e, "unpackHalf2x16(%s)[%u]", b, sel) : mx_S(e, "F(%s)", b);
        if (MXB(i, 49, 1)) src = mx_S(e, "abs(%s)", src);
        if (MXB(i, 45, 1)) src = mx_S(e, "(-%s)", src);
        mx_emit(e, "float f = %s;", src);
        if (ssz == dsz && rop >= 8) mx_emit(e, " f = %s(f);", rnd[rop & 3]);
        if (MXB(i, 50, 1)) mx_emit(e, " f = clamp(f, 0.0, 1.0);");
        if (dsz == 1) mx_emit(e, " %s = packHalf2x16(vec2(f, 0.0));", DST);
        else mx_emit(e, " %s = U(f);", DST);
        if (MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, " cz = f == 0.0 || isnan(f); cs = f < 0.0 || isnan(f); ccf = false; cov = false;");
        }
        break;
    }
    case MXOP_F2I_reg:
    case MXOP_F2I_cbuf: {
        static const char *const rnd[4] = {"roundEven", "floor", "ceil", "trunc"};
        unsigned dsz = MXB(i, 8, 2), ssz = MXB(i, 10, 2), sgn = MXB(i, 12, 1);
        if (dsz == 3 || ssz == 3 || !dsz || !ssz) { mx_fail(e, "F2I.64", "F2I with sizes %u -> %u", ssz, dsz); break; }
        b = op == MXOP_F2I_reg ? R20 : mx_CB(e, i);
        const char *src = ssz == 1 ? mx_S(e, "unpackHalf2x16(%s)[%u]", b, MXB(i, 41, 1)) : mx_S(e, "F(%s)", b);
        if (MXB(i, 45, 1)) src = mx_S(e, "abs(%s)", src);                 /* F2I: abs at 45, neg at 49 */
        if (MXB(i, 49, 1)) src = mx_S(e, "(-%s)", src);
        mx_emit(e, "%s = mx_f2i(%s(%s), %uu);", DST, rnd[MXB(i, 39, 2)], src, (dsz == 1 ? 2u : 0u) + sgn);
        if (MXB(i, 47, 1)) mx_setcc_int(e, mx_D(e, MXB(i, 0, 8)));
        break;
    }
    case MXOP_I2F_reg:
    case MXOP_I2F_cbuf:
    case MXOP_I2F_imm: {
        unsigned fsz = MXB(i, 8, 2), isz = MXB(i, 10, 2), sgn = MXB(i, 13, 1), sel = MXB(i, 41, 2);
        if (isz == 3 || fsz == 3 || !fsz) { mx_fail(e, "I2F.64", "I2F with sizes %u -> %u", isz, fsz); break; }
        b = op == MXOP_I2F_reg ? R20 : op == MXOP_I2F_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        const char *v;
        if (isz == 0) v = sgn ? mx_S(e, "bitfieldExtract(int(%s), %u, 8)", b, sel * 8) : mx_S(e, "bitfieldExtract(%s, %u, 8)", b, sel * 8);
        else if (isz == 1) v = sgn ? mx_S(e, "bitfieldExtract(int(%s), %u, 16)", b, sel * 8) : mx_S(e, "bitfieldExtract(%s, %u, 16)", b, sel * 8);
        else v = sgn ? mx_S(e, "int(%s)", b) : b;
        if (MXB(i, 49, 1) && sgn) v = mx_S(e, "abs(%s)", v);
        mx_emit(e, "float f = float(%s);", v);
        if (MXB(i, 45, 1)) mx_emit(e, " f = -f;");
        if (fsz == 1) mx_emit(e, " %s = packHalf2x16(vec2(f, 0.0));", DST);
        else mx_emit(e, " %s = U(f);", DST);
        if (MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, " cz = f == 0.0; cs = f < 0.0; ccf = false; cov = false;");
        }
        break;
    }
    case MXOP_I2I_reg:
    case MXOP_I2I_cbuf:
    case MXOP_I2I_imm: {
        static const unsigned wd[4] = {8, 16, 32, 0};
        unsigned dw = wd[MXB(i, 8, 2)], sw = wd[MXB(i, 10, 2)], ds = MXB(i, 12, 1), ss = MXB(i, 13, 1), sel = MXB(i, 41, 3);
        if (!dw || !sw) { mx_fail(e, "I2I", "I2I width"); break; }
        b = op == MXOP_I2I_reg ? R20 : op == MXOP_I2I_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "int v = %s;", sw == 32 ? mx_S(e, "int(%s)", b)
                                           : ss ? mx_S(e, "bitfieldExtract(int(%s), %u, %u)", b, sel * 8, sw)
                                                : mx_S(e, "int(bitfieldExtract(%s, %u, %u))", b, sel * 8, sw));
        if (MXB(i, 49, 1)) mx_emit(e, " v = abs(v);");
        if (MXB(i, 45, 1)) mx_emit(e, " v = -v;");
        if (MXB(i, 50, 1)) {
            unsigned max = ds ? (dw == 32 ? 0x7fffffffu : (1u << (dw - 1)) - 1) : (dw == 32 ? 0xffffffffu : (1u << dw) - 1);
            unsigned min = ds && ss ? (dw == 32 ? 0x80000000u : 0u - (1u << (dw - 1))) : 0;
            if (ds && ss) mx_emit(e, " uint res = uint(clamp(v, int(0x%08xu), int(0x%08xu)));", min, max);
            else mx_emit(e, " uint res = clamp(%s, 0x%08xu, 0x%08xu);", ss ? "uint(max(v, 0))" : "uint(v)", min, max);
        } else {
            mx_emit(e, " uint res = %s;", dw == 32 ? "uint(v)" : mx_S(e, "bitfieldExtract(uint(v), 0, %u)", dw));
        }
        mx_emit(e, " %s = res;", DST);
        if (MXB(i, 47, 1)) mx_setcc_int(e, "res");
        break;
    }
    default:
        return emit_half(e, op, i);
    }
    return 1;
}
