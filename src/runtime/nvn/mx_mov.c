#include "mx_internal.h"

static void emit_s2r(Mx *e, uint64_t i) {
    unsigned sr = MXB(i, 20, 8);
    const char *v = NULL;
    switch (sr) {
    case 0x00:
        v = e->in->target == 1 ? mx_S(e, "(%s & 31u)", mx_vk_lane(e)) : "gl_SubGroupInvocationARB";
        break;
    case 0x11:
        v = e->in->stage == MX_GEOMETRY || e->in->stage == MX_TESS_CONTROL ? "uint(gl_InvocationID)" : "0u";
        break;
    case 0x12:
        v = "0x3f800000u";                     /* y direction: +1 (the window origin is applied by glClipControl) */
        break;
    case 0x13:
        v = e->in->stage == MX_FRAGMENT ? "(gl_HelperInvocation ? 0xffffffffu : 0u)" : "0u";
        break;
    case 0x1c:
        v = "0u";                              /* affinity */
        break;
    case 0x1d:
        v = mx_tess_stage(e) ? "(uint(gl_PatchVerticesIn) << 16)" : "0x00ff0000u";      /* invocation info (suyu: patch vertices << 16 in tessellation; 0x00ff0000 otherwise) */
        break;
    case 0x1e:
    case 0x1f:
        v = "0x3f800000u";                     /* viewport w scale factors: 1.0 */
        break;
    case 0x20:
        v = "(gl_LocalInvocationID.x | (gl_LocalInvocationID.y << 16) | (gl_LocalInvocationID.z << 26))";
        break;
    case 0x21: v = "gl_LocalInvocationID.x"; break;
    case 0x22: v = "gl_LocalInvocationID.y"; break;
    case 0x23: v = "gl_LocalInvocationID.z"; break;
    case 0x25: v = "gl_WorkGroupID.x"; break;
    case 0x26: v = "gl_WorkGroupID.y"; break;
    case 0x27: v = "gl_WorkGroupID.z"; break;
    case 0x38:
        v = e->in->target == 1 && e->in->lone_lane ? "1u" : e->in->target == 1 ? (e->uses_sg = 1, "gl_SubgroupEqMask[gl_SubgroupInvocationID >> 5]") : "uint(gl_SubGroupEqMaskARB)";
        break;
    case 0x39:
        v = e->in->target == 1 && e->in->lone_lane ? "0u" : e->in->target == 1 ? (e->uses_sg = 1, "gl_SubgroupLtMask[gl_SubgroupInvocationID >> 5]") : "uint(gl_SubGroupLtMaskARB)";
        break;
    case 0x3a:
        v = e->in->target == 1 && e->in->lone_lane ? "1u" : e->in->target == 1 ? (e->uses_sg = 1, "gl_SubgroupLeMask[gl_SubgroupInvocationID >> 5]") : "uint(gl_SubGroupLeMaskARB)";
        break;
    case 0x3b:
        v = e->in->target == 1 && e->in->lone_lane ? "0xfffffffeu" : e->in->target == 1 ? (e->uses_sg = 1, "gl_SubgroupGtMask[gl_SubgroupInvocationID >> 5]") : "uint(gl_SubGroupGtMaskARB)";
        break;
    case 0x3c:
        v = e->in->target == 1 && e->in->lone_lane ? "0xffffffffu" : e->in->target == 1 ? (e->uses_sg = 1, "gl_SubgroupGeMask[gl_SubgroupInvocationID >> 5]") : "uint(gl_SubGroupGeMaskARB)";
        break;
    case 0x50:
    case 0x52:
        v = "0u";                              /* clocks */
        break;
    }
    if (!v) { mx_fail(e, "S2R", "special register 0x%x", sr); return; }
    if (sr >= 0x20 && sr <= 0x27 && e->in->stage != MX_COMPUTE) v = "0u";
    mx_emit(e, "%s = %s;", DST, v);
}

static void emit_shfl(Mx *e, uint64_t i) {
    /* warp shuffle, as suyu's recompiler: b = lane (bits 20..24 or Rb), c = clamp (bits 0..4)
     * and segment mask (bits 8..12), immediate (bits 34..46) or Rc; Pd (48..50) = the source lane is in range.
     * The 32-lane warp is emulated inside a subgroup of 32 or 64 (lanes 0..31 / 32..63). A fragment stage shuffles
     * inside its quad (the game's own operands are 0..3) from the snapshot mq_rN its dispatcher took at the loop
     * header, where every lane of the quad is present (inside a case a neighbour that has left the loop or
     * sits in another case is not executing, and AMD's Windows compiler then reads it as garbage; the game's
     * killed pixels zero the registers their neighbours will read and EXIT, so those values must stay readable). */
    static const char *const range[4] = {
        "uint mn = tid & seg; mx = mn | (cl & ~seg); src = (sa & ~seg) | mn; ib = int(src) <= int(mx);",
        "mx = (tid & seg) | (cl & ~seg); src = tid - sa; ib = int(src) >= int(mx);",
        "mx = (tid & seg) | (cl & ~seg); src = tid + sa; ib = int(src) <= int(mx);",
        "mx = (tid & seg) | (cl & ~seg); src = tid ^ sa; ib = int(src) <= int(mx);"
    };
    if (e->in->target != 1) { mx_fail(e, "SHFL", "warp shuffle (OpenGL target)"); return; }
    if (e->in->stage == MX_FRAGMENT) e->uses_quad = 1;
    else if (!e->in->lone_lane) e->uses_sg = 1;
    const char *b = MXB(i, 28, 1) ? mx_S(e, "%uu", (unsigned)MXB(i, 20, 5)) : R20;
    const char *c = MXB(i, 29, 1) ? mx_S(e, "%uu", (unsigned)MXB(i, 34, 13)) : R39;
    mx_emit(e, "uint sv = %s, sa = %s, sb = %s, tid = %s & 31u, seg = (sb >> 8) & 31u, cl = sb & 31u, mx, src; bool ib; %s",
            A8, b, c, mx_vk_lane(e), range[MXB(i, 30, 2)]);
    if (e->in->stage == MX_FRAGMENT) {
        unsigned ra = MXB(i, 8, 8);
        if (ra == 255) {
            mx_emit(e, " uint sh = 0u; %s = ib ? sh : sv;", DST);
        } else {
            if (!e->qidx[ra]) e->qidx[ra] = (uint8_t)++e->nqsrc;
            int k = 0;
            while (k < e->nqcase && e->qcase_pc[k] != e->cur_case) k++;
            if (k == e->nqcase) {
                if (k == 256) { mx_fail(e, "SHFL", "more than 256 shuffle cases"); return; }
                e->qcase_pc[e->nqcase++] = e->cur_case;
                e->qcase_mask[k] = 0;
            }
            if (e->qidx[ra] <= 32) e->qcase_mask[k] |= 1u << (e->qidx[ra] - 1);
            mx_emit(e, " uint m = (src ^ tid) & 3u, sh = m == 1u ? mq_r%u.x : m == 2u ? mq_r%u.y : m == 3u ? mq_r%u.z : sv; %s = ib ? sh : sv;",
                    ra, ra, ra, DST);
        }
    } else if (e->in->lone_lane) {
        mx_emit(e, " %s = sv;", DST);      /* no other lane to read: its own value */
    } else {
        mx_emit(e, " uint sh = subgroupShuffle(sv, (src & 31u) | (gl_SubgroupInvocationID & ~31u)); %s = ib ? sh : sv;", DST);
    }
    if (mx_PD(e, MXB(i, 48, 3))) mx_emit(e, " %s = ib;", mx_PD(e, MXB(i, 48, 3)));
}

int mx_emit_mov(Mx *e, int op, uint64_t i) {
    const char *b;
    switch (op) {
    case MXOP_MOV_reg:
    case MXOP_MOV_cbuf:
    case MXOP_MOV_imm:
    case MXOP_MOV32I: {
        unsigned m = op == MXOP_MOV32I ? MXB(i, 12, 4) : MXB(i, 39, 4);
        b = op == MXOP_MOV_reg ? R20 : op == MXOP_MOV_cbuf ? mx_CB(e, i) : op == MXOP_MOV_imm ? mx_I20(e, i) : mx_I32(e, i);
        if (m == 0xf || m == 1) mx_emit(e, "%s = %s;", DST, b);       /* other masks: suyu ignores the move too */
        break;
    }
    case MXOP_SEL_reg:
    case MXOP_SEL_cbuf:
    case MXOP_SEL_imm:
        b = op == MXOP_SEL_reg ? R20 : op == MXOP_SEL_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "%s = %s ? %s : %s;", DST, mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1)), A8, b);
        break;
    case MXOP_PSETP: {
        const char *pa = mx_PR(e, MXB(i, 12, 3), (int)MXB(i, 15, 1));
        const char *pb = mx_PR(e, MXB(i, 29, 3), (int)MXB(i, 32, 1));
        const char *pc_ = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        const char *ra = mx_BOP(e, mx_BOP(e, pa, pb, MXB(i, 24, 2)), pc_, MXB(i, 45, 2));
        const char *rb = mx_BOP(e, mx_BOP(e, mx_S(e, "!%s", pa), pb, MXB(i, 24, 2)), pc_, MXB(i, 45, 2));
        mx_emit(e, "bool qa = %s, qb = %s;", ra, rb);
        if (mx_PD(e, MXB(i, 3, 3))) mx_emit(e, " %s = qa;", mx_PD(e, MXB(i, 3, 3)));
        if (mx_PD(e, MXB(i, 0, 3))) mx_emit(e, " %s = qb;", mx_PD(e, MXB(i, 0, 3)));
        break;
    }
    case MXOP_PSET: {
        const char *pa = mx_PR(e, MXB(i, 12, 3), (int)MXB(i, 15, 1));
        const char *pb = mx_PR(e, MXB(i, 29, 3), (int)MXB(i, 32, 1));
        const char *pc_ = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "uint res = %s ? %s : 0u; %s = res;",
                mx_BOP(e, mx_BOP(e, pa, pb, MXB(i, 24, 2)), pc_, MXB(i, 45, 2)),
                MXB(i, 44, 1) ? "0x3f800000u" : "0xffffffffu", DST);
        if (MXB(i, 47, 1)) {
            e->uses_cc = 1;
            mx_emit(e, " cz = res == 0u; cs = %s; ccf = false; cov = false;", MXB(i, 44, 1) ? "false" : "res != 0u");
        }
        break;
    }
    case MXOP_CSETP: {
        const char *f = mx_FLOW(e, MXB(i, 8, 5)), *bp = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "bool qa = %s, qb = %s;", mx_BOP(e, f, bp, MXB(i, 45, 2)), mx_BOP(e, mx_S(e, "!%s", f), bp, MXB(i, 45, 2)));
        if (mx_PD(e, MXB(i, 3, 3))) mx_emit(e, " %s = qa;", mx_PD(e, MXB(i, 3, 3)));
        if (mx_PD(e, MXB(i, 0, 3))) mx_emit(e, " %s = qb;", mx_PD(e, MXB(i, 0, 3)));
        break;
    }
    case MXOP_CSET: {
        const char *f = mx_FLOW(e, MXB(i, 8, 5)), *bp = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "uint res = %s ? %s : 0u; %s = res;", mx_BOP(e, f, bp, MXB(i, 45, 2)), MXB(i, 44, 1) ? "0x3f800000u" : "0xffffffffu", DST);
        if (MXB(i, 47, 1)) mx_emit(e, " cz = res == 0u; cs = %s; ccf = false; cov = false;", MXB(i, 44, 1) ? "false" : "res != 0u");
        break;
    }
    case MXOP_P2R_imm: {
        unsigned mask = MXB(i, 20, 19) | (MXB(i, 56, 1) ? 0xfff80000u : 0), off = MXB(i, 41, 2) * 8, cc = MXB(i, 40, 1), n = cc ? 4 : 7;
        static const char *const fl[4] = {"cz", "cs", "ccf", "cov"};
        mx_emit(e, "uint res = %s & 0x%08xu;", A8, ~(mask << off));
        for (unsigned k = 0; k < n; k++) if (mask >> k & 1) mx_emit(e, " if (%s) res |= 0x%08xu;", cc ? fl[k] : mx_PR(e, k, 0), 1u << (k + off));
        if (cc) e->uses_cc = 1;
        mx_emit(e, " %s = res;", DST);
        break;
    }
    case MXOP_R2P_reg:
    case MXOP_R2P_cbuf:
    case MXOP_R2P_imm: {
        unsigned off = MXB(i, 41, 2) * 8, cc = MXB(i, 40, 1), n = cc ? 4 : 7;
        static const char *const fl[4] = {"cz", "cs", "ccf", "cov"};
        b = op == MXOP_R2P_reg ? R20 : op == MXOP_R2P_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "uint src = %s, msk = %s;", A8, b);
        for (unsigned k = 0; k < n; k++) mx_emit(e, " if ((msk >> %uu & 1u) != 0u) %s = (src >> %uu & 1u) != 0u;", k, cc ? fl[k] : mx_PD(e, k), k + off);
        if (cc) e->uses_cc = 1;
        break;
    }
    case MXOP_S2R:
        emit_s2r(e, i);
        break;
    case MXOP_VOTE:
        if (e->in->target == 1) {               /* Vulkan: over the 32 lanes of the Maxwell warp inside a subgroup of 32 or 64 */
            unsigned m = MXB(i, 48, 2);
            if (e->in->lone_lane) {
                mx_emit(e, "uint vb = %s ? 1u : 0u, va = 1u;", mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1)));
            } else {
                e->uses_sg = 1;
                mx_emit(e, "uint vb = subgroupBallot(%s)[gl_SubgroupInvocationID >> 5], va = subgroupBallot(true)[gl_SubgroupInvocationID >> 5];",
                        mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1)));
            }
            if (mx_PD(e, MXB(i, 45, 3))) mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 45, 3)), m == 0 ? "vb == va" : m == 1 ? "vb != 0u" : "vb == 0u || vb == va");
            if (MXB(i, 0, 8) != 255) mx_emit(e, " %s = vb;", DST);
        } else {
            const char *p = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
            const char *f = MXB(i, 48, 2) == 0 ? "allInvocationsARB" : MXB(i, 48, 2) == 1 ? "anyInvocationARB" : "allInvocationsEqualARB";
            mx_emit(e, "bool vp = %s;", p);
            if (mx_PD(e, MXB(i, 45, 3))) mx_emit(e, " %s = %s(vp);", mx_PD(e, MXB(i, 45, 3)), f);
            if (MXB(i, 0, 8) != 255) mx_emit(e, " %s = uint(ballotARB(vp));", DST);
        }
        break;
    case MXOP_SHFL:
        emit_shfl(e, i);
        break;
    case MXOP_FSWZADD: {                        /* a * la[q] + b * lb[q], q = the 2-bit field of the swizzle (bits 28..35) for this lane of
                                                 * its quad (suyu's tables: la = 1 -1 1 0, lb = 1 1 -1 1). NDV (bit 38, "no divergence") is a hint: the
                                                 * same arithmetic. CC is not modelled. */
        if (MXB(i, 47, 1)) { mx_fail(e, "FSWZADD", "FSWZADD with CC"); break; }
        const char *lane = e->in->target == 1 ? mx_vk_lane(e) : "gl_SubGroupInvocationARB";
        mx_emit(e, "uint q = (%uu >> ((%s & 3u) << 1)) & 3u;", (unsigned)MXB(i, 28, 8), lane);
        mx_fres(e, i, mx_S(e, "F(%s) * vec4(1.0, -1.0, 1.0, 0.0)[q] + F(%s) * vec4(1.0, 1.0, -1.0, 1.0)[q]", A8, R20), 0, 0);
        break;
    }
    /* SAM / RAM: set / restore the active mask around hand-made quad derivatives (SHFL, FSWZADD, TEX). No-ops: the derivatives
     * of a fragment stage's SHFL make the driver keep the helper lanes active. */
    case MXOP_SAM:
    case MXOP_RAM:
        break;
    case MXOP_VMNMX: {                          /* as suyu: d = op(min/max(a, b), c); a word-wide, selectors 2; op 0 MRG_16H 1 MRG_16L
                                                 * 2 MRG_8B0 3 MRG_8B2 4 ACC 5 MIN 6 MAX; b = Rb (bit 50) or a 16-bit immediate read as a byte */
        unsigned bsel = MXB(i, 28, 2), bw = MXB(i, 29, 2), asel = MXB(i, 36, 2), aw = MXB(i, 37, 2), vop = MXB(i, 51, 3);
        int bsg = (int)MXB(i, 49, 1), dsg = (int)MXB(i, 54, 1), breg = (int)MXB(i, 50, 1);
        if (MXB(i, 47, 1) || MXB(i, 55, 1) || asel != 2 || bsel != 2 || aw != 3 || vop > 6) {
            mx_fail(e, "VMNMX", "VMNMX form %016llx", (unsigned long long)i);
            break;
        }
        if (!breg) bw = 1;
        const char *bv = breg ? R20 : mx_S(e, "%uu", (unsigned)MXB(i, 20, 16));
        const char *ob = bw == 3 ? bv : bsg ? mx_S(e, "uint(bitfieldExtract(int(%s), 0, %d))", bv, bw == 2 ? 16 : 8) : mx_S(e, "bitfieldExtract(%s, 0, %d)", bv, bw == 2 ? 16 : 8);
        const char *lhs = bsg ? mx_S(e, "uint(%s(int(%s), int(%s)))", MXB(i, 56, 1) ? "max" : "min", A8, ob) : mx_S(e, "%s(%s, %s)", MXB(i, 56, 1) ? "max" : "min", A8, ob);
        const char *rc = R39, *res;
        switch (vop) {
        case 0: res = mx_S(e, "bitfieldInsert(%s, %s, 16, 16)", rc, lhs); break;
        case 1: res = mx_S(e, "bitfieldInsert(%s, %s, 0, 16)", rc, lhs); break;
        case 2: res = mx_S(e, "bitfieldInsert(%s, %s, 0, 8)", rc, lhs); break;
        case 3: res = mx_S(e, "bitfieldInsert(%s, %s, 16, 8)", rc, lhs); break;
        case 4: res = mx_S(e, "(%s + %s)", lhs, rc); break;
        default: res = dsg ? mx_S(e, "uint(%s(int(%s), int(%s)))", vop == 5 ? "min" : "max", lhs, rc) : mx_S(e, "%s(%s, %s)", vop == 5 ? "min" : "max", lhs, rc); break;
        }
        mx_emit(e, "uint vl = %s; %s = vl;", res, DST);
        break;
    }
    case MXOP_ISBERD:                           /* as suyu: the default form only, a move (the vertex index of ALD / AST) */
        if (MXB(i, 31, 1) || MXB(i, 32, 1) || MXB(i, 33, 2) || MXB(i, 47, 2)) {
            mx_fail(e, "ISBERD", "ISBERD form %016llx", (unsigned long long)i);
            break;
        }
        mx_emit(e, "%s = %s;", DST, A8);
        break;
    case MXOP_VMAD:
    case MXOP_VSETP: {          /* as suyu: video operands (width 0/1 byte, 2 short, 3 word; immediates 16-bit, no selector
                                 * for VMAD). VMAD: d = a * b + c (no CC / SAT / scale / negation). VSETP: compare (its sign = b's), with
                                 * the boolean op on Pa / !compare on Pb */
        unsigned asel = MXB(i, 36, 2), aw = MXB(i, 37, 2), bsel = MXB(i, 28, 2), bw = MXB(i, 29, 2);
        int asg = (int)MXB(i, 48, 1), bsg = (int)MXB(i, 49, 1), breg = (int)MXB(i, 50, 1);
        if (op == MXOP_VMAD && (MXB(i, 47, 1) || MXB(i, 51, 2) || MXB(i, 53, 3))) {
            mx_fail(e, "VMAD", "VMAD form %016llx", (unsigned long long)i);
            break;
        }
        if (!breg) { bw = 2; if (op == MXOP_VMAD) bsel = 0; }
        const char *va = mx_vid_operand(e, A8, aw, asel, asg);
        const char *vb = mx_vid_operand(e, breg ? R20 : mx_S(e, "%uu", (unsigned)MXB(i, 20, 16)), bw, bsel, bsg);
        if (op == MXOP_VMAD) { mx_emit(e, "%s = %s * %s + %s;", DST, va, vb, R39); break; }
        unsigned cop = MXB(i, 43, 5);
        const char *ca = bsg ? mx_S(e, "int(%s)", va) : va, *cb = bsg ? mx_S(e, "int(%s)", vb) : vb, *cmp;
        switch (cop) {
        case 0: cmp = "false"; break;
        case 1: cmp = mx_S(e, "%s < %s", ca, cb); break;
        case 2: cmp = mx_S(e, "%s == %s", ca, cb); break;
        case 3: cmp = mx_S(e, "%s <= %s", ca, cb); break;
        case 16: cmp = mx_S(e, "%s > %s", ca, cb); break;
        case 17: cmp = mx_S(e, "%s != %s", ca, cb); break;
        case 18: cmp = mx_S(e, "%s >= %s", ca, cb); break;
        case 19: cmp = "true"; break;
        default: mx_fail(e, "VSETP", "compare op %u", cop); cmp = "false"; break;
        }
        if (e->fail) break;
        const char *bp = mx_PR(e, MXB(i, 39, 3), (int)MXB(i, 42, 1));
        mx_emit(e, "bool cmp = %s;", cmp);
        if (mx_PD(e, MXB(i, 3, 3))) mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 3, 3)), mx_BOP(e, "cmp", bp, MXB(i, 45, 2)));
        if (mx_PD(e, MXB(i, 0, 3))) mx_emit(e, " %s = %s;", mx_PD(e, MXB(i, 0, 3)), mx_BOP(e, "!cmp", bp, MXB(i, 45, 2)));
        break;
    }
    case MXOP_NOP:
    case MXOP_DEPBAR:
    case MXOP_MEMBAR:
    case MXOP_VOTE_vtg:
    case MXOP_CCTL:
    case MXOP_CCTLL:
    case MXOP_SSY:
    case MXOP_PBK:
    case MXOP_PCNT:
        break;
    default:
        return 0;
    }
    return 1;
}
