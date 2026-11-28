#include "mx_internal.h"

/* Decode and emit one Maxwell instruction word. Returns after closing its C/GLSL block. */
static void mx_insn(Mx *e, unsigned pc, uint64_t i) {
    int op = mx_decode(i);
    unsigned pred = MXB(i, 16, 3), pneg = MXB(i, 19, 1);
    e->insns++;
    if (pred == 7 && pneg) return;                                /* never executed */
    if (pred != 7) mx_emit(e, "if (%s) ", mx_PR(e, pred, (int)pneg));
    mx_emit(e, "{ ");
    if (!mx_emit_mov(e, op, i) &&
        !mx_emit_alu(e, op, i) &&
        !mx_emit_int(e, op, i) &&
        !mx_emit_mem(e, pc, op, i) &&
        !mx_emit_tex(e, op, i) &&
        !mx_emit_flow(e, pc, op, i)) {
        mx_fail(e, mx_op_name[op], "instruction %s (%016llx) at word %u is not translated",
                mx_op_name[op], (unsigned long long)i, pc);
    }
    mx_emit(e, " }\n");
}

/* Build the fragment stage epilogue executed on EXIT after leaving the control-flow dispatcher. */
static void build_fragment_exit(Mx *e, const MxIn *in) {
    uint32_t omap, flags;
    unsigned reg = 0;
    size_t n = 0;
    memcpy(&omap, in->code + 0x48, 4);
    memcpy(&flags, in->code + 0x4c, 4);
    for (unsigned rt = 0; rt < 8; rt++) {
        if (!((omap >> (rt * 4)) & 15)) continue;
        n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "frag%u = vec4(", rt);
        for (unsigned k = 0; k < 4; k++, reg++) {
            if ((omap >> (rt * 4 + k)) & 1) {
                e->regs[reg] = 1;
                n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "F(r%u)%s", reg, k < 3 ? ", " : "");
            } else {
                n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "0.0%s", k < 3 ? ", " : "");
            }
        }
        n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "); ");
        if (rt == 0) {
            e->uses_alpha = 1;
            n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "if (!mx_alpha_ok(frag0.a)) discard; ");
        }
    }
    if (flags & 1) {
        e->regs[reg] = 1;
        n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "gl_SampleMask[0] = int(r%u); ", reg);
    }
    if (flags & 2) {
        e->regs[reg + 1] = 1;
        n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "gl_FragDepth = F(r%u); ", reg + 1);
    }
    if (in->fragdebug && (omap & 15)) {
        n += (size_t)snprintf(e->exitcode + n, sizeof e->exitcode - n, "frag0 = vec4(1.0, 0.0, 1.0, 1.0); ");
    }
}

static void emit_shader_blocks(Mx *e, const MxIn *in) {
    /* A vertex stage with no step back runs its blocks once, in order: a jump leaves its block (continue ends the do) and
     * the blocks up to the target skip themselves. In the dispatcher every jump is a new trip through all the cases, per lane: the
     * goo's skinning stage (98 cases, about 120 jumps a vertex) took 5.7 ms of an RX 9070 XT's frame that way, 0.13 ms like this.
     * Fragment stages stay: their quad reads depend on how the lanes of a quad move through the blocks.
     * Except a long chain with shuffles: the clouds of erasure (#5318 .. #5438, 26 to 49 blocks cut at their quad SHFLs)
     * cost an RX 9070 XT 5.6 ns a fragment in the wave-uniform dispatcher, 0.14 ns in order. There the snapshot of a shuffle's block is taken just
     * before it, between two blocks, where every lane of every quad is (a lane that left waits there with its registers frozen, as in
     * the dispatcher; one that jumped ahead waits too, as at a Maxwell reconvergence point, where the dispatcher let it run on: the
     * clouds' jumps are uniform for the draw and land on the next block). Shorter shuffle stages keep the dispatcher.
     * And a long chain with no shuffle: the gold cracks' 16-step parallax march (#7760 and its variants, 31 blocks) cost an
     * RX 9070 XT 0.59 ns a fragment that way, 0.06 like this. Shorter stages stay: all 1,644 of them in order gave no clear gain outside
     * this family, and a wrong quad read could then be anywhere in the game. */
    int chain = 0;
    for (unsigned pc = 1; pc < e->words && !e->fail; pc++) {
        if (e->reach[pc]) chain += e->leader[pc];
    }
    e->seq = e->any_jump && !e->has_back && (in->stage == MX_VERTEX || (in->stage == MX_FRAGMENT && in->target == 1 && chain >= 16));
    for (unsigned pc = 1; pc < e->words && !e->fail; pc++) {
        if (!e->reach[pc]) continue;
        if (e->leader[pc] && e->any_jump) {
            if (e->qlead[pc] && pc != 1 && !e->seq) mx_emit(e, "{ pc = %uu; continue; }\n", pc);      /* through the header: the snapshot first */
            if (!e->seq) {
                mx_emit(e, "case %uu:\n", pc);
            } else {
                if (e->blocks) mx_emit(e, " pc = %uu; } while (false);\n", pc);
                if (e->qlead[pc]) {                 /* the sources of the block's leading SHFLs (analyze: no SHFL there reads another's result) */
                    uint8_t done[256] = {0};
                    for (unsigned q = pc; q < e->words; q++) {
                        if ((q & 3) == 0 || !e->reach[q]) continue;
                        if ((q != pc && e->leader[q]) || mx_decode(MXW(q)) != MXOP_SHFL) break;
                        if (MXB(MXW(q), 16, 3) == 7 && MXB(MXW(q), 19, 1)) continue;      /* @!PT: insn emits nothing */
                        unsigned ra = MXB(MXW(q), 8, 8);
                        if (ra != 255 && !done[ra]) { done[ra] = 1; mx_emit(e, " mq_r%u = mx_quad3(r%u);\n", ra, ra); }
                    }
                }
                mx_emit(e, " do { if (pc != %uu) continue;\n", pc);
            }
            e->blocks++;
            e->cur_case = pc;
        }
        mx_insn(e, pc, MXW(pc));
    }
}

int mx_translate(const MxIn *in, MxOut *out) {
    Mx *e = calloc(1, sizeof *e);
    char *res = NULL;
    memset(out, 0, sizeof *out);
    e->in = in;
    e->code = in->code;
    int hdr = in->stage == MX_COMPUTE ? 0 : 0x50;                  /* a compute stage has no program header */
    if (in->code_len < hdr + 0x10 || !in->code) {
        snprintf(out->why, sizeof out->why, "no code");
        strcpy(out->op, "no code");
        free(e);
        return 0;
    }
    e->base = in->code + hdr;
    e->words = (unsigned)(in->code_len - hdr) / 8;
    e->reach = calloc(e->words + 8, 1);
    e->leader = calloc(e->words + 8, 1);
    e->qlead = calloc(e->words + 8, 1);
    e->jt = calloc(e->words + 8, sizeof *e->jt);
    e->stk_of = calloc(e->words + 8, sizeof *e->stk_of);
    if (in->stage == MX_COMPUTE) {
        e->lmem_words = in->lmem_bytes > 65536 ? 16384 : (in->lmem_bytes + 3) / 4;
        e->smem_words = in->smem_bytes > (1u << 20) ? (1u << 18) : (in->smem_bytes + 3) / 4;
    } else {
        uint32_t lo, hi;
        memcpy(&lo, in->code + 4, 4);
        memcpy(&hi, in->code + 8, 4);
        uint64_t lsize = (lo & 0xffffff) | ((uint64_t)(hi & 0xffffff) << 24);
        e->lmem_words = lsize > 65536 ? 16384 : (unsigned)((lsize + 3) / 4);
    }
    {
        static const unsigned hw[6] = {0, 4, 3, 1, 2, 0};          /* hardware stage order: vertex, tess control, tess eval, geometry, fragment */
        e->ssbo_word0 = in->stage == MX_COMPUTE ? 0x310 / 4 : (0x110 + 0x100 * hw[in->stage]) / 4;
    }
    if (in->stage == MX_GEOMETRY) mx_fail(e, "geometry stage", "stage %d is not supported", in->stage);
    if (in->stage == MX_TESS_EVAL && !(in->tess_prim == 4 || in->tess_prim == 7 || in->tess_prim == 0x8e7a)) {
        mx_fail(e, "tessellation mode", "primitive mode 0x%x", in->tess_prim);
    }
    if (in->stage == MX_FRAGMENT) build_fragment_exit(e, in);
    if (!e->fail) mx_analyze(e);
    emit_shader_blocks(e, in);
    if (e->fail) {
        snprintf(out->why, sizeof out->why, "%s", e->why);
        snprintf(out->op, sizeof out->op, "%s", e->failop);
        goto done;
    }
    uint32_t pv = 0;
    int ploc = 0;
    res = mx_assemble_shader(e, &pv, &ploc);
    out->prev_cbufs = pv;
    out->prev_loc = ploc;
    out->glsl = res;
    out->cbufs = e->cbufs;
    out->in_attr = e->in_attr;
    out->out_attr = e->out_attr;
    out->tex_units = e->tex_units;
    out->int_dep = in->stage == MX_VERTEX ? e->in_attr : e->tex_units;
    out->ssbos = e->ssbos;
    out->ssbo_written = e->uses_gstore ? e->ssbos : 0;
    out->images = e->images;
    out->images_read = e->images_read;
    out->images_written = e->images_written;
    memcpy(out->image_gl_format, e->image_fmt, sizeof out->image_gl_format);
    memcpy(out->image_type, e->image_type, sizeof out->image_type);
    out->insns = e->insns;
    out->blocks = e->blocks;
    out->uses_alpha = e->uses_alpha;
    out->nsmp = e->nsmp;
    memcpy(out->smp, e->smp, sizeof out->smp);
done:
    free(e->s);
    free(e->reach);
    free(e->leader);
    free(e->qlead);
    free(e->jt);
    free(e->stk_of);
    free(e->stks);
    free(e);
    return res != NULL;
}
