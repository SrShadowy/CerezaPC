#include "mx_internal.h"

int mx_emit_int(Mx *e, int op, uint64_t i) {
    const char *b;
    switch (op) {
    case MXOP_IADD_reg:
    case MXOP_IADD_cbuf:
    case MXOP_IADD_imm:
    case MXOP_IADD32I: {
        int is32 = op == MXOP_IADD32I;
        int po = is32 ? MXB(i, 55, 2) == 3 : MXB(i, 48, 2) == 3;
        int x = (int)(is32 ? MXB(i, 53, 1) : MXB(i, 43, 1));
        int cc = (int)(is32 ? MXB(i, 52, 1) : MXB(i, 47, 1));
        int nega = !po && (is32 ? MXB(i, 56, 1) : MXB(i, 49, 1));
        int negb = !is32 && !po && MXB(i, 48, 1);
        if (is32 ? MXB(i, 54, 1) : MXB(i, 50, 1)) { mx_fail(e, "IADD.SAT", "saturating IADD"); break; }
        b = op == MXOP_IADD_reg ? R20 : op == MXOP_IADD_cbuf ? mx_CB(e, i) : op == MXOP_IADD_imm ? mx_I20(e, i) : mx_I32(e, i);
        const char *a = nega ? mx_S(e, "(0u - %s)", A8) : A8;
        const char *bb = negb ? mx_S(e, "(0u - %s)", b) : b;
        const char *ci = po ? (x ? "(uint(ccf) + 1u)" : "1u") : (x ? "uint(ccf)" : "0u");
        if (x) e->uses_cc = 1;
        if (cc) mx_emit(e, "%s = mx_addc(%s, %s, %s);", DST, a, bb, ci);
        else mx_emit(e, "%s = %s + %s%s%s;", DST, a, bb, strcmp(ci, "0u") ? " + " : "", strcmp(ci, "0u") ? ci : "");
        if (cc) e->uses_cc = 1;
        break;
    }
    case MXOP_IADD3_reg:
    case MXOP_IADD3_cbuf:
    case MXOP_IADD3_imm: {
        const char *a = A8, *c3 = R39;
        b = op == MXOP_IADD3_reg ? R20 : op == MXOP_IADD3_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        unsigned shift = 0;
        if (op == MXOP_IADD3_reg) {
            static const char *const half[3] = {"%s", "(%s & 0xffffu)", "(%s >> 16)"};
            if (MXB(i, 35, 2) == 3 || MXB(i, 33, 2) == 3 || MXB(i, 31, 2) == 3 || MXB(i, 37, 2) == 3) {
                mx_fail(e, "IADD3", "IADD3 half/shift mode 3");
                break;
            }
            a = mx_S(e, half[MXB(i, 35, 2)], a);
            b = mx_S(e, half[MXB(i, 33, 2)], b);
            c3 = mx_S(e, half[MXB(i, 31, 2)], c3);
            shift = MXB(i, 37, 2);
        }
        if (MXB(i, 51, 1)) a = mx_S(e, "(0u - %s)", a);
        if (MXB(i, 50, 1)) b = mx_S(e, "(0u - %s)", b);
        if (MXB(i, 49, 1)) c3 = mx_S(e, "(0u - %s)", c3);
        if (MXB(i, 48, 1)) {
            e->uses_cc = 1;
            mx_emit(e, "uint l1 = %s + %s + uint(ccf);", a, b);
        } else {
            mx_emit(e, "uint l1 = %s + %s;", a, b);
        }
        if (shift == 1) mx_emit(e, " l1 = l1 >> 16;");                 /* suyu also models a 33rd bit here; ignored */
        else if (shift == 2) mx_emit(e, " l1 = l1 << 16;");
        if (MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, " %s = mx_addc(l1, %s, 0u);", DST, c3);
        } else {
            mx_emit(e, " %s = l1 + %s;", DST, c3);
        }
        break;
    }
    case MXOP_ISCADD_reg:
    case MXOP_ISCADD_cbuf:
    case MXOP_ISCADD_imm:
    case MXOP_ISCADD32I: {
        int is32 = op == MXOP_ISCADD32I, nega = !is32 && MXB(i, 49, 1), negb = !is32 && MXB(i, 48, 1), po = nega && negb;
        unsigned sh = is32 ? MXB(i, 53, 5) : MXB(i, 39, 5);
        b = op == MXOP_ISCADD_reg ? R20 : op == MXOP_ISCADD_cbuf ? mx_CB(e, i) : op == MXOP_ISCADD_imm ? mx_I20(e, i) : mx_I32(e, i);
        const char *a = A8;
        if (po) {
            b = mx_S(e, "(%s + 1u)", b);
        } else {
            if (nega) a = mx_S(e, "(0u - %s)", a);
            if (negb) b = mx_S(e, "(0u - %s)", b);
        }
        if (is32 ? MXB(i, 52, 1) : MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, "%s = mx_addc(%s << %uu, %s, 0u);", DST, a, sh, b);
        } else {
            mx_emit(e, "%s = (%s << %uu) + %s;", DST, a, sh, b);
        }
        break;
    }
    case MXOP_XMAD_reg:
    case MXOP_XMAD_rc:
    case MXOP_XMAD_cr:
    case MXOP_XMAD_imm: {
        unsigned hb, psl, mrg, x, sel;
        const char *sb, *sc;
        switch (op) {
        case MXOP_XMAD_reg:
            sb = R20; sc = R39; hb = MXB(i, 35, 1); psl = MXB(i, 36, 1);
            mrg = MXB(i, 37, 1); x = MXB(i, 38, 1); sel = MXB(i, 50, 3); break;
        case MXOP_XMAD_rc:
            sb = R39; sc = mx_CB(e, i); hb = MXB(i, 52, 1); psl = 0;
            mrg = 0; x = MXB(i, 54, 1); sel = MXB(i, 50, 2); break;
        case MXOP_XMAD_cr:
            sb = mx_CB(e, i); sc = R39; hb = MXB(i, 52, 1); psl = MXB(i, 55, 1);
            mrg = MXB(i, 56, 1); x = MXB(i, 54, 1); sel = MXB(i, 50, 2); break;
        default:
            sb = mx_S(e, "0x%xu", MXB(i, 20, 16)); sc = R39; hb = 0; psl = MXB(i, 36, 1);
            mrg = MXB(i, 37, 1); x = MXB(i, 38, 1); sel = MXB(i, 50, 3); break;
        }
        unsigned sa = MXB(i, 48, 1), sbs = MXB(i, 49, 1), ha = MXB(i, 53, 1);
        const char *oa = sa ? mx_S(e, "uint(bitfieldExtract(int(%s), %u, 16))", A8, ha * 16) : mx_S(e, "bitfieldExtract(%s, %u, 16)", A8, ha * 16);
        const char *ob = sbs ? mx_S(e, "uint(bitfieldExtract(int(%s), %u, 16))", sb, hb * 16) : mx_S(e, "bitfieldExtract(%s, %u, 16)", sb, hb * 16);
        const char *ocv = NULL;
        switch (sel) {
        case 0: ocv = sc; break;
        case 1: ocv = mx_S(e, "(%s & 0xffffu)", sc); break;
        case 2: ocv = mx_S(e, "(%s >> 16)", sc); break;
        case 4: ocv = mx_S(e, "((%s << 16) + %s)", sb, sc); break;
        }
        if (!ocv) { mx_fail(e, "XMAD.CSFU", "XMAD select mode %u", sel); break; }
        mx_emit(e, "uint prod = %s * %s%s;", oa, ob, psl ? " << 16" : "");
        if (MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, " uint res = mx_addc(prod, %s, %s);", ocv, x ? "uint(ccf)" : "0u");
        } else {
            mx_emit(e, " uint res = prod + %s%s;", ocv, x ? " + uint(ccf)" : "");
        }
        if (x) e->uses_cc = 1;
        if (mrg) mx_emit(e, " res = (res & 0xffffu) | (%s << 16);", sb);
        mx_emit(e, " %s = res;", DST);
        break;
    }
    case MXOP_IMNMX_reg:
    case MXOP_IMNMX_cbuf:
    case MXOP_IMNMX_imm: {
        if (MXB(i, 43, 2)) { mx_fail(e, "IMNMX.XLO", "IMNMX mode %u", MXB(i, 43, 2)); break; }
        b = op == MXOP_IMNMX_reg ? R20 : op == MXOP_IMNMX_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        const char *p = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        if (MXB(i, 48, 1)) mx_emit(e, "uint res = uint(%s ? min(int(%s), int(%s)) : max(int(%s), int(%s)));", p, A8, b, A8, b);
        else mx_emit(e, "uint res = %s ? min(%s, %s) : max(%s, %s);", p, A8, b, A8, b);
        mx_emit(e, " %s = res;", DST);
        if (MXB(i, 47, 1)) mx_setcc_int(e, "res");
        break;
    }
    case MXOP_ISET_reg:
    case MXOP_ISET_cbuf:
    case MXOP_ISET_imm: {
        b = op == MXOP_ISET_reg ? R20 : op == MXOP_ISET_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        const char *cmp = MXB(i, 43, 1) ? mx_ICMPX(e, MXB(i, 49, 3), (int)MXB(i, 48, 1), A8, b)
                                        : mx_ICMP(e, MXB(i, 49, 3), (int)MXB(i, 48, 1), A8, b);
        mx_emit(e, "uint res = %s ? %s : 0u; %s = res;",
                mx_BOP(e, cmp, mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1)), MXB(i, 45, 2)),
                MXB(i, 44, 1) ? "0x3f800000u" : "0xffffffffu", DST);
        if (MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, " cz = res == 0u; cs = %s; ccf = false; cov = false;", MXB(i, 44, 1) ? "false" : "res != 0u");
        }
        break;
    }
    case MXOP_ISETP_reg:
    case MXOP_ISETP_cbuf:
    case MXOP_ISETP_imm: {
        b = op == MXOP_ISETP_reg ? R20 : op == MXOP_ISETP_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        const char *cmp = MXB(i, 43, 1) ? mx_ICMPX(e, MXB(i, 49, 3), (int)MXB(i, 48, 1), A8, b)
                                        : mx_ICMP(e, MXB(i, 49, 3), (int)MXB(i, 48, 1), A8, b);
        const char *bp = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "bool cmp = %s;", cmp);
        if (mx_PD(e, MXB(i, 3, 3))) mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 3, 3)), mx_BOP(e, "cmp", bp, MXB(i, 45, 2)));
        if (mx_PD(e, MXB(i, 0, 3))) mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 0, 3)), mx_BOP(e, "!cmp", bp, MXB(i, 45, 2)));
        break;
    }
    case MXOP_ICMP_reg:
    case MXOP_ICMP_rc:
    case MXOP_ICMP_cr:
    case MXOP_ICMP_imm: {
        const char *sa, *operand;
        switch (op) {
        case MXOP_ICMP_reg: sa = R20; operand = R39; break;
        case MXOP_ICMP_rc: sa = R39; operand = mx_CB(e, i); break;
        case MXOP_ICMP_cr: sa = mx_CB(e, i); operand = R39; break;
        default: sa = mx_I20(e, i); operand = R39; break;
        }
        mx_emit(e, "%s = %s ? %s : %s;", DST, mx_ICMP(e, MXB(i, 49, 3), (int)MXB(i, 48, 1), operand, "0u"), A8, sa);
        break;
    }
    case MXOP_SHL_reg:
    case MXOP_SHL_cbuf:
    case MXOP_SHL_imm:
        if (MXB(i, 43, 1) || MXB(i, 47, 1)) { mx_fail(e, "SHL.X/CC", "SHL with X or CC"); break; }
        b = op == MXOP_SHL_reg ? R20 : op == MXOP_SHL_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        if (MXB(i, 39, 1)) mx_emit(e, "%s = %s << (%s & 31u);", DST, A8, b);
        else mx_emit(e, "uint sh = %s; %s = sh >= 32u ? 0u : %s << sh;", b, DST, A8);
        break;
    case MXOP_SHR_reg:
    case MXOP_SHR_cbuf:
    case MXOP_SHR_imm: {
        if (MXB(i, 43, 1) || MXB(i, 47, 1)) { mx_fail(e, "SHR.X/CC", "SHR with X or CC"); break; }
        b = op == MXOP_SHR_reg ? R20 : op == MXOP_SHR_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        const char *base = MXB(i, 40, 1) ? mx_S(e, "bitfieldReverse(%s)", A8) : A8;
        if (MXB(i, 48, 1)) mx_emit(e, "uint sh = %s; %s = uint(int(%s) >> int(%s));", b, DST, base, MXB(i, 39, 1) ? "sh & 31u" : "min(sh, 31u)");
        else mx_emit(e, "uint sh = %s; %s = %s;", b, DST, MXB(i, 39, 1) ? mx_S(e, "%s >> (sh & 31u)", base) : mx_S(e, "sh >= 32u ? 0u : %s >> sh", base));
        break;
    }
    case MXOP_SHF_l_reg:
    case MXOP_SHF_l_imm:
    case MXOP_SHF_r_reg:
    case MXOP_SHF_r_imm: {
        int right = op == MXOP_SHF_r_reg || op == MXOP_SHF_r_imm;
        unsigned ms = MXB(i, 37, 2);
        if (MXB(i, 47, 1) || MXB(i, 48, 2) || ms == 1) { mx_fail(e, "SHF", "SHF with CC/X or undefined max shift"); break; }
        b = (op == MXOP_SHF_l_reg || op == MXOP_SHF_r_reg) ? R20 : mx_I20(e, i);
        mx_emit(e, "uint sh = %s; sh = %s; uint64_t v = packUint2x32(uvec2(%s, %s));", b,
                MXB(i, 50, 1) ? (ms == 0 ? "sh & 31u" : "sh & 63u") : (ms == 0 ? "min(sh, 32u)" : "min(sh, 63u)"), A8, R39);
        if (!right) mx_emit(e, " v = sh >= 64u ? 0ul : v << sh; %s = unpackUint2x32(v).y;", DST);
        else if (ms == 3) mx_emit(e, " v = uint64_t(int64_t(v) >> sh); %s = unpackUint2x32(v).x;", DST);
        else mx_emit(e, " v = sh >= 64u ? 0ul : v >> sh; %s = unpackUint2x32(v).x;", DST);
        break;
    }
    case MXOP_BFE_reg:
    case MXOP_BFE_cbuf:
    case MXOP_BFE_imm:
        b = op == MXOP_BFE_reg ? R20 : op == MXOP_BFE_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "uint res = mx_bfe(%s, %s, %s); %s = res;",
                MXB(i, 40, 1) ? mx_S(e, "bitfieldReverse(%s)", A8) : A8, b, MXB(i, 48, 1) ? "true" : "false", DST);
        if (MXB(i, 47, 1)) mx_setcc_int(e, "res");
        break;
    case MXOP_BFI_reg:
    case MXOP_BFI_rc:
    case MXOP_BFI_cr:
    case MXOP_BFI_imm: {
        const char *ctl, *base;
        switch (op) {
        case MXOP_BFI_reg: ctl = R20; base = R39; break;
        case MXOP_BFI_rc: ctl = R39; base = mx_CB(e, i); break;
        case MXOP_BFI_cr: ctl = mx_CB(e, i); base = R39; break;
        default: ctl = mx_I20(e, i); base = R39; break;
        }
        mx_emit(e, "uint res = mx_bfi(%s, %s, %s); %s = res;", base, A8, ctl, DST);
        if (MXB(i, 47, 1)) mx_setcc_int(e, "res");
        break;
    }
    case MXOP_LOP_reg:
    case MXOP_LOP_cbuf:
    case MXOP_LOP_imm:
    case MXOP_LOP32I: {
        static const char *const lop[3] = {"&", "|", "^"};
        int is32 = op == MXOP_LOP32I;
        unsigned o = is32 ? MXB(i, 53, 2) : MXB(i, 41, 2);
        if (is32 ? MXB(i, 57, 1) : MXB(i, 43, 1)) { mx_fail(e, "LOP.X", "LOP with X"); break; }
        b = op == MXOP_LOP_reg ? R20 : op == MXOP_LOP_cbuf ? mx_CB(e, i) : op == MXOP_LOP_imm ? mx_I20(e, i) : mx_I32(e, i);
        const char *a = (is32 ? MXB(i, 55, 1) : MXB(i, 39, 1)) ? mx_S(e, "~%s", A8) : A8;
        const char *bb = (is32 ? MXB(i, 56, 1) : MXB(i, 40, 1)) ? mx_S(e, "~%s", b) : b;
        mx_emit(e, "uint res = %s; %s = res;", o == 3 ? bb : mx_S(e, "%s %s %s", a, lop[o], bb), DST);
        if (!is32 && mx_PD(e, MXB(i, 48, 3))) {
            unsigned po = MXB(i, 44, 2);
            mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 48, 3)), po == 0 ? "false" : po == 1 ? "true" : po == 2 ? "res == 0u" : "res != 0u");
        }
        if (is32 ? MXB(i, 52, 1) : MXB(i, 47, 1)) mx_setcc_int(e, "res");
        break;
    }
    case MXOP_LOP3_reg:
    case MXOP_LOP3_cbuf:
    case MXOP_LOP3_imm: {
        unsigned lut = op == MXOP_LOP3_reg ? MXB(i, 28, 8) : MXB(i, 48, 8);
        if ((op == MXOP_LOP3_reg && MXB(i, 38, 1)) || MXB(i, 47, 1)) { mx_fail(e, "LOP3.X/CC", "LOP3 with X or CC"); break; }
        b = op == MXOP_LOP3_reg ? R20 : op == MXOP_LOP3_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "uint la = %s, lb = %s, lc = %s, res = 0u;", A8, b, R39);
        for (unsigned k = 0; k < 8; k++) {
            if (lut >> k & 1) {
                mx_emit(e, " res |= %sla & %slb & %slc;",
                        (0xF0 >> k & 1) ? "" : "~", (0xCC >> k & 1) ? "" : "~", (0xAA >> k & 1) ? "" : "~");
            }
        }
        mx_emit(e, " %s = res;", DST);
        if (op == MXOP_LOP3_reg && mx_PD(e, MXB(i, 48, 3))) {
            unsigned po = MXB(i, 36, 2);
            mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 48, 3)), po == 0 ? "false" : po == 1 ? "true" : po == 2 ? "res == 0u" : "res != 0u");
        }
        break;
    }
    case MXOP_POPC_reg:
    case MXOP_POPC_cbuf:
    case MXOP_POPC_imm:
        b = op == MXOP_POPC_reg ? R20 : op == MXOP_POPC_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "%s = uint(bitCount(%s%s));", DST, MXB(i, 40, 1) ? "~" : "", b);
        break;
    case MXOP_FLO_reg:
    case MXOP_FLO_cbuf:
    case MXOP_FLO_imm:
        if (MXB(i, 47, 1)) { mx_fail(e, "FLO.CC", "FLO with CC"); break; }
        b = op == MXOP_FLO_reg ? R20 : op == MXOP_FLO_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "uint res = uint(findMSB(%s(%s%s)));", MXB(i, 48, 1) ? "int" : "uint", MXB(i, 40, 1) ? "~" : "", b);
        if (MXB(i, 41, 1)) mx_emit(e, " if (res != 0xffffffffu) res ^= 31u;");
        mx_emit(e, " %s = res;", DST);
        break;
    default:
        return 0;
    }
    return 1;
}
