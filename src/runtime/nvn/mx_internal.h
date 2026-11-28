#ifndef MX_INTERNAL_H
#define MX_INTERNAL_H

#include "mx_translate.h"
#include "mx_ops.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MXB(x, lo, n) ((unsigned)(((x) >> (lo)) & ((1ull << (n)) - 1)))
#define MAXSTK 16
#define MX_LOOP_MAX 4096u
#define MXW(k) (*(const uint64_t *)(e->base + (size_t)(k) * 8))

#define A8  mx_X(e, MXB(i, 8, 8))
#define R20 mx_X(e, MXB(i, 20, 8))
#define R39 mx_X(e, MXB(i, 39, 8))
#define DST mx_D(e, MXB(i, 0, 8))

typedef struct {
    uint8_t tok[MAXSTK];                                 /* 1 SSY, 2 PBK, 3 PCNT, 4 PEXIT */
    uint32_t tgt[MAXSTK];
    int n;
} Stk;

typedef struct {
    const MxIn *in;
    const uint8_t *code;
    unsigned words;
    char *s;
    size_t len, cap;
    int fail;
    char why[200], failop[40];
    uint32_t cbufs, in_attr, out_attr, tex_units, clip_out, ssbos;
    uint8_t regs[256], preds[8], in_comp[32], in_mode[32];
    int uses_gmem, uses_gstore, uses_cc, uses_layer_out, uses_vp_out, uses_psize, uses_lmem, insns, blocks, any_jump, uses_alpha;
    uint8_t *reach, *leader;
    const uint8_t *base;
    uint32_t gubos;
    unsigned smem_words;
    int uses_smem, uses_fcs, uses_tf, uses_sg, nbar, has_back, seq, uses_quad;
    uint8_t *qlead;
    uint8_t qidx[256];
    int nqsrc;
    unsigned qcase_pc[256];
    uint32_t qcase_mask[256];
    int nqcase;
    unsigned cur_case;
    int uses_guard, uses_kill, uses_spun;
    uint64_t gatom;
    uint32_t images, images_read, images_written;
    uint16_t image_fmt[8];
    uint8_t image_type[8];
    uint32_t *jt;
    Stk *stks;
    int nstk, capstk;
    uint16_t *stk_of;
    char ring[24][1200];
    int ri;
    char exitcode[4096];
    unsigned lmem_words, ssbo_word0;
    struct { uint8_t unit, shadow; uint16_t binding; char type[24]; } smp[64];
    int nsmp;
} Mx;

int mx_decode(uint64_t insn);
void mx_emit(Mx *e, const char *fmt, ...);
const char *mx_S(Mx *e, const char *fmt, ...);
void mx_fail(Mx *e, const char *op, const char *fmt, ...);
void mx_loop_guard(Mx *e, int back);

int mx_c0_unbacked(const Mx *e);
const char *mx_vk_lane(Mx *e);
const char *mx_X(Mx *e, unsigned r);
const char *mx_D(Mx *e, unsigned r);
const char *mx_CB(Mx *e, uint64_t i);
const char *mx_I20(Mx *e, uint64_t i);
const char *mx_F20(Mx *e, uint64_t i);
const char *mx_I32(Mx *e, uint64_t i);
const char *mx_FN(Mx *e, const char *bits, int absv, int neg);
const char *mx_PR(Mx *e, unsigned p, int neg);
const char *mx_PD(Mx *e, unsigned p);
const char *mx_BOP(Mx *e, const char *a, const char *b, unsigned op);
const char *mx_ICMP(Mx *e, unsigned op, int sgn, const char *a, const char *b);
const char *mx_ICMPX(Mx *e, unsigned op, int sgn, const char *a, const char *b);
const char *mx_FCMP(Mx *e, unsigned op, const char *a, const char *b);
const char *mx_FLOW(Mx *e, unsigned t);
void mx_setcc_int(Mx *e, const char *res);
void mx_fres(Mx *e, uint64_t i, const char *expr, int sat, int cc);
const char *mx_kg(const Mx *e);
const char *mx_fmz_mul(Mx *e, const char *a, const char *b, int fmz);

int mx_tess_stage(const Mx *e);
const char *mx_attr_in(Mx *e, unsigned a, const char *vx);
int mx_vk_clip(const MxIn *in);
void mx_attr_out(Mx *e, unsigned a, const char *v);
const char *mx_vid_operand(Mx *e, const char *v, unsigned w, unsigned sel, int sg);
const char *mx_patch_attr(Mx *e, unsigned p, int write);
const char *mx_HX(Mx *e, const char *r, unsigned sw, int absv, int neg);
void mx_hres(Mx *e, uint64_t i, const char *expr, int sat, unsigned merge, int fmz_zero, const char *za, const char *zb, const char *zc);
const char *mx_img_qualifier(uint16_t fmt, int *cls);

int mx_emit_mov(Mx *e, int op, uint64_t i);
int mx_emit_alu(Mx *e, int op, uint64_t i);
int mx_emit_int(Mx *e, int op, uint64_t i);
int mx_emit_mem(Mx *e, unsigned pc, int op, uint64_t i);
int mx_emit_tex(Mx *e, int op, uint64_t i);
int mx_emit_flow(Mx *e, unsigned pc, int op, uint64_t i);

void mx_analyze(Mx *e);
char *mx_assemble_shader(Mx *e, uint32_t *out_pv, int *out_ploc);

#endif
