#include "mx_internal.h"

/* ---------------------------------------------------------------- control flow emit */
int mx_emit_flow(Mx *e, unsigned pc, int op, uint64_t i) {
    switch (op) {
    case MXOP_BRA: {
        int off = (int)(MXB(i, 20, 24) << 8) >> 8;
        unsigned tgt = (unsigned)((int)pc + 1 + off / 8);
        if ((tgt & 3) == 0) tgt++;
        if (MXB(i, 0, 5) == 0 || MXB(i, 0, 5) == 28) break;       /* never taken (the analysis did not follow it either) */
        mx_emit(e, "if (%s) { ", mx_FLOW(e, MXB(i, 0, 5)));
        mx_loop_guard(e, tgt <= pc);
        mx_emit(e, "pc = %uu; continue; }", tgt);
        break;
    }
    case MXOP_SYNC:
    case MXOP_BRK:
    case MXOP_CONT:
        if (MXB(i, 0, 5) == 0 || MXB(i, 0, 5) == 28) break;
        if (!e->jt[pc]) { mx_fail(e, mx_op_name[op], "%s without a matching token at word %u", mx_op_name[op], pc); break; }
        mx_emit(e, "if (%s) { ", mx_FLOW(e, MXB(i, 0, 5)));
        mx_loop_guard(e, e->jt[pc] <= pc);
        mx_emit(e, "pc = %uu; continue; }", e->jt[pc]);
        break;
    case MXOP_BRX: {
        int off = (int)(MXB(i, 20, 24) << 8) >> 8;
        /* A table entry may point at a scheduling word (every 4th word of the code is one, not an instruction): execution
         * then starts at the word after it. brx_targets() below makes the case LABEL of such a target t + 1; the value
         * computed here at run time must get the same step, or the branch finds no case and the stage ends with its
         * outputs at their defaults. Found 2026-10-09 (bounded round): the layout shader's "window frame" texture
         * coordinate table (13 entries) has entries on scheduling words; frame kind 12 = the body of the header pill of the
         * stage select screen left the stage with texture coordinate (0,0) = a transparent texel. */
        mx_emit(e, "if (%s) { ", mx_FLOW(e, MXB(i, 0, 5)));
        mx_loop_guard(e, 1);      /* the target is known only at run time: counted as a step back */
        mx_emit(e, "pc = (%uu + %s + 0x%08xu) >> 3; if ((pc & 3u) == 0u) pc++; continue; }", pc * 8 + 8, A8, (uint32_t)off);
        break;
    }
    case MXOP_EXIT:
        if (e->any_jump) mx_emit(e, "if (%s) { pc = 0u; continue; }", mx_FLOW(e, MXB(i, 0, 5)));      /* the outputs after the loop */
        else mx_emit(e, "if (%s) { %s return; }", mx_FLOW(e, MXB(i, 0, 5)), e->exitcode);
        break;
    default:
        return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------- control flow analysis */
static int stk_id(Mx *e, const Stk *s) {
    for (int k = 0; k < e->nstk; k++) {
        if (e->stks[k].n == s->n &&
            !memcmp(e->stks[k].tok, s->tok, (size_t)s->n) &&
            !memcmp(e->stks[k].tgt, s->tgt, sizeof s->tgt[0] * (size_t)s->n)) {
            return k;
        }
    }
    if (e->nstk == e->capstk) {
        e->capstk = e->capstk * 2 + 16;
        e->stks = realloc(e->stks, sizeof *e->stks * (size_t)e->capstk);
    }
    e->stks[e->nstk] = *s;
    return e->nstk++;
}

/* suyu indirect_branch_table_track.cpp: BRX Ra <- LDC Ra, c[n][Rb + off] <- SHL Rb, Rc, imm <- IMNMX Rc, Rd, max */
static int brx_targets(Mx *e, unsigned pc, uint64_t i, unsigned *out, int max) {
    unsigned reg = MXB(i, 8, 8), k = pc, cb = 0, ldc_src = 0, shl_src = 0, n = 0;
    int stage = 0, cboff = 0;
    while (k > 1 && stage < 3) {
        k--;
        if ((k & 3) == 0) continue;
        uint64_t w = MXW(k);
        int o = mx_decode(w);
        if (stage == 0 && o == MXOP_LDC && MXB(w, 0, 8) == reg && MXB(w, 48, 3) == 4 && MXB(w, 44, 2) == 0) {
            cb = MXB(w, 36, 5);
            cboff = (int)(int16_t)MXB(w, 20, 16);
            ldc_src = MXB(w, 8, 8);
            stage = 1;
        } else if (stage == 1 && o == MXOP_SHL_imm && MXB(w, 0, 8) == ldc_src) {
            shl_src = MXB(w, 8, 8);
            stage = 2;
        } else if (stage == 2 && o == MXOP_IMNMX_imm && MXB(w, 0, 8) == shl_src) {
            if (MXB(w, 56, 1)) return -1;
            n = MXB(w, 20, 19) + 1;
            stage = 3;
        }
    }
    if (stage != 3) return -1;
    if (cb != 1 || !e->in->cdata) return -2;
    int off = (int)(MXB(i, 20, 24) << 8) >> 8, cnt = 0;
    for (unsigned q = 0; q < n && cnt < max; q++) {
        uint32_t byte = (uint32_t)cboff + q * 4, v;
        if (byte + 4 > e->in->cdata_size) return -3;
        memcpy(&v, e->in->cdata + byte, 4);
        unsigned t = (pc * 8 + 8 + (uint32_t)off + v) >> 3;
        if ((t & 3) == 0) t++;
        out[cnt++] = t;
    }
    return cnt;
}

void mx_analyze(Mx *e) {
    unsigned *wpc = malloc(sizeof(unsigned) * ((size_t)e->words * 2 + 64)), nw = 0, cap = e->words * 2 + 64;
    uint16_t *wst = malloc(sizeof(uint16_t) * cap);
    Stk empty;
    memset(&empty, 0, sizeof empty);
    wpc[nw] = 1;
    wst[nw++] = (uint16_t)stk_id(e, &empty);
    e->leader[1] = 1;
    while (nw && !e->fail) {
        nw--;
        unsigned pc = wpc[nw];
        int sid = wst[nw];
        for (; pc < e->words; pc++) {
            if ((pc & 3) == 0) continue;
            if (e->reach[pc]) break;                              /* joins an analysed path (first stack wins, as in suyu) */
            e->reach[pc] = 1;
            e->stk_of[pc] = (uint16_t)sid;
            uint64_t i = MXW(pc);
            int op = mx_decode(i), never = MXB(i, 16, 3) == 7 && MXB(i, 19, 1), always = MXB(i, 16, 3) == 7 && !MXB(i, 19, 1);
            unsigned ft = MXB(i, 0, 5);
            if (never) continue;
            if (op == MXOP_SSY || op == MXOP_PBK || op == MXOP_PCNT || op == MXOP_PEXIT) {
                int off = (int)(MXB(i, 20, 24) << 8) >> 8;
                unsigned tgt = (unsigned)((int)pc + 1 + off / 8);
                if ((tgt & 3) == 0) tgt++;
                if (MXB(i, 5, 1)) { mx_fail(e, mx_op_name[op], "%s through a constant buffer", mx_op_name[op]); break; }
                Stk s = e->stks[sid];
                if (s.n == MAXSTK) { mx_fail(e, "flow stack", "flow stack deeper than %d", MAXSTK); break; }
                s.tok[s.n] = op == MXOP_SSY ? 1 : op == MXOP_PBK ? 2 : op == MXOP_PCNT ? 3 : 4;
                s.tgt[s.n++] = tgt;
                sid = stk_id(e, &s);
                continue;
            }
            if (op == MXOP_BRA) {
                int off = (int)(MXB(i, 20, 24) << 8) >> 8;
                unsigned tgt = (unsigned)((int)pc + 1 + off / 8);
                if ((tgt & 3) == 0) tgt++;
                if (MXB(i, 5, 1)) { mx_fail(e, "BRA.CC", "branch through a constant buffer"); break; }
                if (ft == 0 || ft == 28) continue;                   /* flow test never true */
                if (tgt >= e->words) { mx_fail(e, "BRA", "branch target %u outside the code", tgt); break; }
                e->leader[tgt] = 1; e->any_jump = 1;
                if (tgt <= pc) e->has_back = 1;
                if (nw >= cap) break;
                wpc[nw] = tgt; wst[nw++] = (uint16_t)sid;
                if (always && ft == 15) break;
                continue;
            }
            if (op == MXOP_SYNC || op == MXOP_BRK || op == MXOP_CONT) {
                uint8_t tok = op == MXOP_SYNC ? 1 : op == MXOP_BRK ? 2 : 3;
                Stk s = e->stks[sid];
                int k = s.n - 1;
                while (k >= 0 && s.tok[k] != tok) k--;
                if (k < 0) { mx_fail(e, mx_op_name[op], "%s with no matching token at word %u", mx_op_name[op], pc); break; }
                if (ft == 0 || ft == 28) continue;
                unsigned tgt = s.tgt[k];
                s.n = k;
                e->jt[pc] = tgt; e->leader[tgt] = 1; e->any_jump = 1;
                if (tgt <= pc) e->has_back = 1;
                if (tgt >= e->words) { mx_fail(e, mx_op_name[op], "target outside the code"); break; }
                if (nw >= cap) break;
                wpc[nw] = tgt; wst[nw++] = (uint16_t)stk_id(e, &s);
                if (always && ft == 15) break;
                continue;
            }
            if (op == MXOP_BRX) {
                unsigned tg[256];
                int n = brx_targets(e, pc, i, tg, 256);
                if (n < 0) {
                    mx_fail(e, "BRX", n == -2 ? "BRX table not in constant buffer 1" : n == -3 ? "BRX table outside the constants" : "BRX table not found");
                    break;
                }
                for (int k = 0; k < n; k++) {
                    if (tg[k] >= e->words) { mx_fail(e, "BRX", "BRX target outside the code"); break; }
                    e->leader[tg[k]] = 1;
                    if (tg[k] <= pc) e->has_back = 1;
                    if (nw < cap) { wpc[nw] = tg[k]; wst[nw++] = (uint16_t)sid; }
                }
                e->any_jump = 1;
                if (always && ft == 15) break;
                continue;
            }
            if (op == MXOP_BAR && e->in->stage == MX_COMPUTE && e->in->target == 1) {      /* the thread resumes at a case of its own */
                unsigned nx = pc + 1;
                if ((nx & 3) == 0) nx++;
                if (nx < e->words) { e->leader[nx] = 1; e->any_jump = 1; e->nbar++; }
                continue;
            }
            if (op == MXOP_EXIT) { if (always && ft == 15) break; continue; }
            if (op == MXOP_CAL || op == MXOP_JCAL || op == MXOP_RET || op == MXOP_JMP ||
                op == MXOP_JMX || op == MXOP_LONGJMP || op == MXOP_PRET) {
                mx_fail(e, mx_op_name[op], "subroutine / absolute jump %s", mx_op_name[op]);
                break;
            }
        }
    }
    free(wpc);
    free(wst);
    /* a fragment SHFL reads its quad from the snapshot the dispatcher takes at its loop header, so the case it is in
     * must start at the header: a SHFL that is not the first instruction of its case, or whose source an earlier SHFL of the
     * case wrote, starts a new case; a case that starts with a SHFL is entered through (qlead). */
    if (e->in->stage == MX_FRAGMENT && e->in->target == 1 && !e->fail) {
        unsigned other = 0, lead = 1;
        uint8_t wrote[256];
        memset(wrote, 0, sizeof wrote);
        for (unsigned pc = 1; pc < e->words; pc++) {
            if ((pc & 3) == 0 || !e->reach[pc]) continue;
            if (e->leader[pc]) { lead = pc; other = 0; memset(wrote, 0, sizeof wrote); }
            uint64_t i = MXW(pc);
            if (mx_decode(i) != MXOP_SHFL) { other++; continue; }
            unsigned ra = MXB(i, 8, 8), rd = MXB(i, 0, 8);
            if (other || (ra != 255 && wrote[ra])) { e->leader[pc] = 1; lead = pc; other = 0; memset(wrote, 0, sizeof wrote); }
            e->qlead[lead] = 1;
            e->any_jump = 1;
            if (rd != 255) wrote[rd] = 1;
        }
    }
}

