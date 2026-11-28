#include "mx_internal.h"

const char *mx_opcode_name(uint64_t insn) {
    for (size_t k = 0; k < sizeof mx_op_table / sizeof mx_op_table[0]; k++) {
        if ((insn & mx_op_table[k].mask) == mx_op_table[k].value) return mx_op_name[mx_op_table[k].op];
    }
    return "INVALID";
}

int mx_decode(uint64_t insn) {
    for (size_t k = 0; k < sizeof mx_op_table / sizeof mx_op_table[0]; k++) {
        if ((insn & mx_op_table[k].mask) == mx_op_table[k].value) return mx_op_table[k].op;
    }
    return MXOP_INVALID;
}

/* ---------------------------------------------------------------- text */
void mx_emit(Mx *e, const char *fmt, ...) {
    va_list ap;
    if (e->len + 4096 > e->cap) {
        e->cap = e->cap * 2 + 65536;
        e->s = realloc(e->s, e->cap);
    }
    va_start(ap, fmt);
    e->len += (size_t)vsnprintf(e->s + e->len, e->cap - e->len, fmt, ap);
    va_end(ap);
}

const char *mx_S(Mx *e, const char *fmt, ...) {      /* formatted temporary (ring of buffers) */
    char *b = e->ring[e->ri++ % 24];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof e->ring[0], fmt, ap);
    va_end(ap);
    return b;
}

void mx_fail(Mx *e, const char *op, const char *fmt, ...) {
    va_list ap;
    if (e->fail) return;
    e->fail = 1;
    snprintf(e->failop, sizeof e->failop, "%s", op);
    va_start(ap, fmt);
    vsnprintf(e->why, sizeof e->why, fmt, ap);
    va_end(ap);
}

/* A jump back to an earlier instruction (a loop) in a vertex, fragment or tessellation stage is counted; after
 * MX_LOOP_MAX of them (MxIn.loopdebug, if set) the dispatcher is left as at an EXIT, with the outputs the stage has. On an
 * RTX 5070 the GPU hung in a lighting fragment stage (VK_ERROR_DEVICE_LOST at the end of the opening movie); a wrong
 * pixel beats a lost device. Compute stages are left alone: they may loop over a whole buffer.
 * shortcut: the limit is a guess above the longest loop seen (that lighting stage: 2 x 32 lights x (32 bits + 2 BRX), about
 * 2,240 jumps back at most); raise it if a stage loses detail. */
void mx_loop_guard(Mx *e, int back) {
    if (!back || e->in->stage == MX_COMPUTE || e->seq) return;
    e->uses_guard = 1;
    if (e->in->loopdebug && e->in->stage == MX_FRAGMENT && strstr(e->exitcode, "frag0 = ")) e->uses_spun = 1;
    mx_emit(e, "if (++mx_back > %uu) { %spc = 0u; continue; } ",
            e->in->loopdebug ? e->in->loopdebug : MX_LOOP_MAX,
            e->uses_spun ? "mx_spun = true; " : "");
}

/* ---------------------------------------------------------------- operands */
/* Finding 124. Vulkan, a graphics stage: the rest of c0 is NVN's driver constant buffer, which no pipeline layout of ours
 * declares (layout_bindings starts at c1). Reading it named a binding the layout lacks: invalid Vulkan that NVIDIA lets
 * through and AMD's compiler refuses (VK_ERROR_INITIALIZATION_FAILED). Seen as the point size limit c0[0x610] of
 * particle vertex shaders, which Vulkan ignores (mx_psize; the size comes from MXPC): it reads 0. */
int mx_c0_unbacked(const Mx *e) {
    return e->in->target == 1 && e->in->stage != MX_COMPUTE;
}

/* A lane on Vulkan. gl_SubgroupInvocationID is no place in a quad in a fragment stage: AMD's compiler (Windows, AMDVLK) leaves whole
 * quad mode early and counts it over the live lanes, so one helper lane shifts every lane after it in the wave. The pixel says where it is. */
const char *mx_vk_lane(Mx *e) {
    if (e->in->stage == MX_FRAGMENT) return "((uint(gl_FragCoord.x) & 1u) | (uint(gl_FragCoord.y) & 1u) << 1)";
    if (e->in->lone_lane) return "0u";         /* MxIn.lone_lane */
    e->uses_sg = 1;
    return "gl_SubgroupInvocationID";
}

const char *mx_X(Mx *e, unsigned r) {
    if (r == 255) return "0u";
    e->regs[r] = 1;
    return mx_S(e, "r%u", r);
}

const char *mx_D(Mx *e, unsigned r) {
    if (r == 255) return "rz";
    e->regs[r] = 1;
    return mx_S(e, "r%u", r);
}

const char *mx_CB(Mx *e, uint64_t i) {                /* c[bits 34..38][bits 20..33 words] */
    unsigned b = MXB(i, 34, 5), w = MXB(i, 20, 14);
    if (b == 0 && w >= e->ssbo_word0 && w < e->ssbo_word0 + 64) {     /* NVN storage buffer descriptor {address, size}: a tagged fake address */
        unsigned k = (w - e->ssbo_word0) / 4, f = (w - e->ssbo_word0) & 3;
        if (f == 0) {
            e->ssbos |= 1u << k;
            return mx_S(e, "0x%08xu", (k + 1) << 27);
        }
        return f == 2 ? "0x07fffffcu" : "0u";
    }
    if (b == 0 && e->in->stage == MX_COMPUTE && w >= 0x210 / 4 && w < 0x210 / 4 + 60) {
        /* compute: the descriptor {address, size} of uniform buffer n, at c0 byte 0x210 + 16n. The compute engine has 8 constant
         * buffer slots only, so the game's compiler reaches the uniform buffers that do not fit (seen: 6, 7, 8) through global
         * memory (LDG). Tag 17 + n; mx_ldg reads the same block the constant buffer path uses (c3 + n). */
        unsigned n = (w - 0x210 / 4) / 4, f = (w - 0x210 / 4) & 3;
        if (f == 0) {
            e->gubos |= 1u << n;
            e->cbufs |= 1u << (3 + n);
            return mx_S(e, "0x%08xu", (17 + n) << 27);
        }
        return f == 2 ? "0x07fffffcu" : "0u";
    }
    if (b == 0 && mx_c0_unbacked(e)) return "0u";
    e->cbufs |= 1u << b;
    return mx_S(e, "c%u[%uu]", b, w);
}

const char *mx_I20(Mx *e, uint64_t i) {
    uint32_t v = MXB(i, 20, 19);
    if (MXB(i, 56, 1)) v |= 0xfff80000u;
    return mx_S(e, "0x%08xu", v);
}

const char *mx_F20(Mx *e, uint64_t i) {
    return mx_S(e, "0x%08xu", (MXB(i, 20, 19) << 12) | (MXB(i, 56, 1) << 31));
}

const char *mx_I32(Mx *e, uint64_t i) {
    return mx_S(e, "0x%08xu", MXB(i, 20, 32));
}

const char *mx_FN(Mx *e, const char *bits, int absv, int neg) {
    return mx_S(e, "%s%s(F(%s))", neg ? "-" : "", absv ? "abs" : "", bits);
}

const char *mx_PR(Mx *e, unsigned p, int neg) {
    if (p == 7) return neg ? "false" : "true";
    e->preds[p] = 1;
    return mx_S(e, "%sp%u", neg ? "!" : "", p);
}

const char *mx_PD(Mx *e, unsigned p) {
    if (p == 7) return NULL;
    e->preds[p] = 1;
    return mx_S(e, "p%u", p);
}

const char *mx_BOP(Mx *e, const char *a, const char *b, unsigned op) {
    if (op == 0) return mx_S(e, "(%s && %s)", a, b);
    if (op == 1) return mx_S(e, "(%s || %s)", a, b);
    if (op == 2) return mx_S(e, "(%s != %s)", a, b);
    mx_fail(e, "BOP", "invalid boolean operation 3");
    return "false";
}

const char *mx_ICMP(Mx *e, unsigned op, int sgn, const char *a, const char *b) {
    static const char *const o[8] = {"false", "<", "==", "<=", ">", "!=", ">=", "true"};
    if (op == 0 || op == 7) return o[op];
    if (sgn && op != 2 && op != 5) return mx_S(e, "(int(%s) %s int(%s))", a, o[op], b);
    return mx_S(e, "(%s %s %s)", a, o[op], b);
}

/* extended (.X) integer compare: uses the carry and zero flags of the previous (lower) compare, as suyu */
const char *mx_ICMPX(Mx *e, unsigned op, int sgn, const char *a, const char *b) {
    e->uses_cc = 1;
    const char *im = mx_S(e, "(%s + ~%s + uint(ccf))", a, b);
    const char *flip = sgn ? "false" : mx_S(e, "((int(%s) < 0) != (int(%s) < 0))", a, b);
    const char *lt = mx_S(e, "(%s ? int(%s) >= 0 : int(%s) < 0)", flip, im, im);
    const char *gt = mx_S(e, "(%s ? int(%s) <= 0 : int(%s) > 0)", flip, im, im);
    const char *ge = mx_S(e, "(%s ? int(%s) < 0 : int(%s) >= 0)", flip, im, im);
    switch (op) {
    case 0: return "false";
    case 1: return lt;
    case 2: return mx_S(e, "(%s == 0u && cz)", im);
    case 3: return mx_S(e, "(%s || (%s == 0u && cz))", lt, im);
    case 4: return mx_S(e, "(%s || (%s == 0u && !cz))", gt, im);
    case 5: return mx_S(e, "(%s != 0u || !cz)", im);
    case 6: return mx_S(e, "(%s || (%s == 0u && cz))", ge, im);
    }
    return "true";
}

const char *mx_FCMP(Mx *e, unsigned op, const char *a, const char *b) {
    static const char *const o[8] = {"", "<", "==", "<=", ">", "!=", ">=", ""};
    unsigned base = op & 7;
    if (op == 0) return "false";
    if (op == 15) return "true";
    if (op == 7) return mx_S(e, "(!isnan(%s) && !isnan(%s))", a, b);
    if (op == 8) return mx_S(e, "(isnan(%s) || isnan(%s))", a, b);
    if (op < 8) {
        if (op == 5) return mx_S(e, "(%s < %s || %s > %s)", a, b, a, b);       /* ordered not-equal */
        return mx_S(e, "(%s %s %s)", a, o[base], b);
    }
    if (op == 13) return mx_S(e, "(%s != %s)", a, b);                           /* GLSL != is already unordered */
    return mx_S(e, "((%s %s %s) || isnan(%s) || isnan(%s))", a, o[base], b, a, b);
}

const char *mx_FLOW(Mx *e, unsigned t) {
    static const char *const f[32] = {
        "false", "((cs && !cz) != cov)", "(!cs && cz)", "(cs != (cz || cov))",
        "((!cs != cov) && !cz)", "(!cz)", "(cs == cov)", "(!cs || !cz)",
        "(cs && cz)", "(cs != cov)", "cz", "((cs != cov) || cz)",
        "(!cs != (cz || cov))", "(cs || !cz)", "((!cs || cz) != cov)", "true",
        "(!cov)", "(!ccf)", "(!cs)", "(cz || !ccf)", "(ccf && !cz)", "cs", "ccf", "cov",
        NULL, NULL, NULL, NULL, "false", NULL, "(cs || cz)", "(!cs && !cz)"};
    if (t >= 32 || !f[t]) {
        mx_fail(e, "flow test", "condition code test %u", t);
        return "false";
    }
    if (t != 0 && t != 15 && t != 28) e->uses_cc = 1;
    return f[t];
}

void mx_setcc_int(Mx *e, const char *res) {
    e->uses_cc = 1;
    mx_emit(e, " cz = %s == 0u; cs = int(%s) < 0; ccf = false; cov = false;", res, res);
}

/* ---------------------------------------------------------------- results */
/* float result with optional saturation and condition code */
void mx_fres(Mx *e, uint64_t i, const char *expr, int sat, int cc) {
    mx_emit(e, "float f = %s;", expr);
    if (sat) mx_emit(e, " f = clamp(f, 0.0, 1.0);");
    mx_emit(e, " %s = U(f);", DST);
    if (cc) {
        e->uses_cc = 1;
        mx_emit(e, " cz = f == 0.0 || isnan(f); cs = f < 0.0 || isnan(f); ccf = false; cov = false;");
    }
}

/* a killed pixel runs on (see KIL) but, as a helper invocation would, stores nothing any more */
const char *mx_kg(const Mx *e) {
    return e->in->stage == MX_FRAGMENT ? "if (!mx_kill) " : "";
}

const char *mx_fmz_mul(Mx *e, const char *a, const char *b, int fmz) {
    if (!fmz) return mx_S(e, "%s * %s", a, b);
    return mx_S(e, "((%s == 0.0 || %s == 0.0) ? 0.0 : %s * %s)", a, b, a, b);
}

/* ---------------------------------------------------------------- attributes */
int mx_tess_stage(const Mx *e) {
    return e->in->stage == MX_TESS_CONTROL || e->in->stage == MX_TESS_EVAL;
}

/* vx: the vertex of a tessellation stage's input arrays (ALD's vertex register), NULL elsewhere */
const char *mx_attr_in(Mx *e, unsigned a, const char *vx) {
    unsigned c = (a >> 2) & 3, st = (unsigned)e->in->stage;
    const char *ix = mx_tess_stage(e) ? mx_S(e, "[%s]", vx ? vx : "0u") : "";
    if (a >= 0x80 && a < 0x280) {
        unsigned n = (a - 0x80) >> 4;
        e->in_attr |= 1u << n;
        e->in_comp[n] |= (uint8_t)(1u << c);
        if (st == MX_VERTEX && (e->in->int_attrs >> n & 1)) return mx_S(e, "uint(in_attr%u[%u])", n, c);
        return mx_S(e, "U(in_attr%u%s[%u])", n, ix, c);
    }
    if (mx_tess_stage(e)) {
        if (a >= 0x70 && a < 0x80) return mx_S(e, "U(gl_in%s.gl_Position[%u])", ix, c);
        if (a == 0x60) return "uint(gl_PrimitiveID)";
        if (st == MX_TESS_EVAL && (a == 0x2f0 || a == 0x2f4)) return mx_S(e, "U(gl_TessCoord[%u])", (a - 0x2f0) >> 2);
    }
    if (st == MX_FRAGMENT) {
        if (a >= 0x70 && a < 0x80 && c < 2 && e->in->screen_scale && e->in->target == 1) {
            e->uses_fcs = 1;
            return mx_S(e, c ? "U(gl_FragCoord[1] * mx_fcs_y)" : "U(gl_FragCoord[0] * mx_fcs)");
        }
        if (a >= 0x70 && a < 0x80) return mx_S(e, "U(gl_FragCoord[%u])", c);
        if (a == 0x3fc) return "(gl_FrontFacing ? 0xffffffffu : 0u)";
        if ((a == 0x2e0 || a == 0x2e4) && e->in->target == 1 && c == 1) return "U(1.0 - gl_PointCoord[1])";      /* Vulkan: t runs the other way (flipped viewport) */
        if (a == 0x2e0 || a == 0x2e4) return mx_S(e, "U(gl_PointCoord[%u])", c);
        if (a == 0x60) return "uint(gl_PrimitiveID)";
        if (a == 0x64) return "uint(gl_Layer)";
        if (a == 0x68) return "uint(gl_ViewportIndex)";
        if (a >= 0x2c0 && a < 0x2e0) return mx_S(e, "U(gl_ClipDistance[%u])", (a - 0x2c0) >> 2);
    }
    if (st == MX_VERTEX) {
        if (a == 0x2f8) return e->in->target == 1 ? "uint(gl_InstanceIndex - gl_BaseInstance)" : "uint(gl_InstanceID)";
        if (a == 0x2fc) return e->in->target == 1 ? "uint(gl_VertexIndex)" : "uint(gl_VertexID)";
        if (a == 0x400) return "uint(gl_BaseInstance)";
        if (a == 0x404) return "uint(gl_BaseVertex)";
        if (a == 0x408) return "uint(gl_DrawID)";
    }
    mx_fail(e, "attribute read", "read of attribute 0x%x in stage %u", a, st);
    return "0u";
}

/* Round 17: clip distances in the Vulkan text. OpenGL clips by gl_ClipDistance[i] only when
 * GL_CLIP_DISTANCEi is enabled, and nvn_gl.c never enables one; Vulkan clips by every element the vertex stage DECLARES,
 * and an element the code did not write on the path taken is undefined (the array is sized by the highest index written).
 * WT_VK_CLIP: 0 = as before (declared, not initialised); 1 = every element starts at 0.0 (on the plane = kept) and is
 * clipped only by what the code writes; 2 = the writes go to a plain array and nothing is clipped, as in OpenGL. */
#define MX_VK_CLIP_DEFAULT 0
int mx_vk_clip(const MxIn *in) {
    static int m = -1;
    if (m < 0) {
        const char *s = getenv("WT_VK_CLIP");
        m = s && s[0] ? atoi(s) : MX_VK_CLIP_DEFAULT;
    }
    return in->target == 1 ? m : 0;
}

void mx_attr_out(Mx *e, unsigned a, const char *v) {
    unsigned c = (a >> 2) & 3, st = (unsigned)e->in->stage;
    if (st == MX_TESS_CONTROL) {                    /* the invocation's own output vertex (suyu: [gl_InvocationID]) */
        if (a >= 0x70 && a < 0x80) mx_emit(e, " gl_out[gl_InvocationID].gl_Position[%u] = F(%s);", c, v);
        else if (a >= 0x80 && a < 0x280) {
            e->out_attr |= 1u << ((a - 0x80) >> 4);
            mx_emit(e, " out_attr%u[gl_InvocationID][%u] = F(%s);", (a - 0x80) >> 4, c, v);
        } else mx_fail(e, "attribute store", "tessellation control store to attribute 0x%x", a);
        return;
    }
    if (st != MX_VERTEX && st != MX_TESS_EVAL) {
        mx_fail(e, "attribute store", "attribute store in stage %d", e->in->stage);
        return;
    }
    if (a >= 0x70 && a < 0x80) mx_emit(e, " gl_Position[%u] = F(%s);", c, v);
    else if (a >= 0x80 && a < 0x280) {
        e->out_attr |= 1u << ((a - 0x80) >> 4);
        mx_emit(e, " out_attr%u[%u] = F(%s);", (a - 0x80) >> 4, c, v);
    }
    else if (a == 0x6c && st == MX_TESS_EVAL) mx_emit(e, " /* point size 0x6c ignored (no point mode) */");
    else if (a == 0x6c) {
        e->uses_psize = 1;
        mx_emit(e, e->in->target == 1 ? " mx_psize = F(%s);" : " gl_PointSize = F(%s);", v);
    }
    else if (a >= 0x2c0 && a < 0x2e0) {
        e->clip_out |= 1u << ((a - 0x2c0) >> 2);
        mx_emit(e, mx_vk_clip(e->in) == 2 ? " mx_clip[%u] = F(%s);" : " gl_ClipDistance[%u] = F(%s);", (a - 0x2c0) >> 2, v);
    }
    else if (a == 0x64) { e->uses_layer_out = 1; mx_emit(e, " gl_Layer = int(%s);", v); }
    else if (a == 0x68) { e->uses_vp_out = 1; mx_emit(e, " gl_ViewportIndex = int(%s);", v); }
    else if ((a >= 0x280 && a < 0x2c0) || (a >= 0x300 && a < 0x3a0) || a == 0x2e8) mx_emit(e, " /* legacy output 0x%x ignored */", a);
    else mx_fail(e, "attribute store", "store to attribute 0x%x", a);
}

/* a video instruction's operand (suyu ExtractVideoOperandValue): width 0 / 1 = byte sel, 2 = short sel, 3 = the word */
const char *mx_vid_operand(Mx *e, const char *v, unsigned w, unsigned sel, int sg) {
    if (w == 3) return v;
    unsigned bits = w == 2 ? 16 : 8;
    return sg ? mx_S(e, "uint(bitfieldExtract(int(%s), %u, %u))", v, sel * bits, bits)
              : mx_S(e, "bitfieldExtract(%s, %u, %u)", v, sel * bits, bits);
}

/* patch attribute p (address / 4; suyu's IR::Patch): 0..3 the outer tessellation levels, 4 / 5 the inner ones, 6 + 4k + c
 * component c of generic patch vector k (not supported). write: the lvalue (float) of the control stage, else the value as uint. */
const char *mx_patch_attr(Mx *e, unsigned p, int write) {
    const char *lv;
    if (p < 4) lv = mx_S(e, "gl_TessLevelOuter[%u]", p);
    else if (p < 6) lv = mx_S(e, "gl_TessLevelInner[%u]", p - 4);
    else {
        mx_fail(e, "patch attribute", "generic patch attribute %u (shortcut: not declared; control stages read only the 6 levels)", p);
        return "0u";
    }
    return write ? lv : mx_S(e, "U(%s)", lv);
}

/* ---------------------------------------------------------------- half floats & images */
const char *mx_HX(Mx *e, const char *r, unsigned sw, int absv, int neg) {
    const char *v = mx_S(e, "H(%s, %uu)", r, sw);
    if (absv) v = mx_S(e, "abs(%s)", v);
    if (neg) v = mx_S(e, "(-%s)", v);
    return v;
}

void mx_hres(Mx *e, uint64_t i, const char *expr, int sat, unsigned merge, int fmz_zero, const char *za, const char *zb, const char *zc) {
    mx_emit(e, "vec2 h = %s;", expr);
    if (fmz_zero && !sat) mx_emit(e, " h = mix(h, %s, bvec2(%s.x == 0.0 || %s.x == 0.0, %s.y == 0.0 || %s.y == 0.0));", zc, za, zb, za, zb);
    if (sat) mx_emit(e, " h = clamp(h, 0.0, 1.0);");
    unsigned rd = MXB(i, 0, 8);
    mx_emit(e, " %s = HM(%s, h, %uu);", mx_D(e, rd), mx_X(e, rd), merge);
}

/* GLSL layout qualifier of an OpenGL internal format usable for images; *cls: 0 float / normalised, 1 unsigned integer, 2 signed integer.
 * NULL when the format is unknown (0) or has no image format qualifier. */
const char *mx_img_qualifier(uint16_t fmt, int *cls) {
    static const struct { uint16_t gl; uint8_t cls; const char *q; } t[] = {
        {0x8814, 0, "rgba32f"}, {0x881A, 0, "rgba16f"}, {0x8230, 0, "rg32f"}, {0x822F, 0, "rg16f"},
        {0x8C3A, 0, "r11f_g11f_b10f"}, {0x822E, 0, "r32f"}, {0x822D, 0, "r16f"},
        {0x805B, 0, "rgba16"}, {0x8059, 0, "rgb10_a2"}, {0x8058, 0, "rgba8"}, {0x822C, 0, "rg16"},
        {0x822B, 0, "rg8"}, {0x822A, 0, "r16"}, {0x8229, 0, "r8"},
        {0x8F9B, 0, "rgba16_snorm"}, {0x8F97, 0, "rgba8_snorm"}, {0x8F99, 0, "rg16_snorm"},
        {0x8F95, 0, "rg8_snorm"}, {0x8F98, 0, "r16_snorm"}, {0x8F94, 0, "r8_snorm"},
        {0x8D70, 1, "rgba32ui"}, {0x8D76, 1, "rgba16ui"}, {0x906F, 1, "rgb10_a2ui"}, {0x8D7C, 1, "rgba8ui"},
        {0x823C, 1, "rg32ui"}, {0x823A, 1, "rg16ui"}, {0x8238, 1, "rg8ui"}, {0x8236, 1, "r32ui"},
        {0x8234, 1, "r16ui"}, {0x8232, 1, "r8ui"},
        {0x8D82, 2, "rgba32i"}, {0x8D88, 2, "rgba16i"}, {0x8D8E, 2, "rgba8i"}, {0x823B, 2, "rg32i"},
        {0x8239, 2, "rg16i"}, {0x8237, 2, "rg8i"}, {0x8235, 2, "r32i"}, {0x8233, 2, "r16i"}, {0x8231, 2, "r8i"}
    };
    if (cls) *cls = 0;
    for (size_t k = 0; k < sizeof t / sizeof t[0]; k++) {
        if (t[k].gl == fmt) {
            if (cls) *cls = t[k].cls;
            return t[k].q;
        }
    }
    return NULL;
}
