#include "mx_internal.h"

/* SULD / SUST with the image handle in a register: the shaders load that register from the bound image slot's
 * handle word (MOV rN, c2[72 + 2k]) shortly before. The last instruction before pc,
 * in code order, that writes the register must be that load; the slot k, else -1 (the stage is not translated). */
static int handle_slot(Mx *e, unsigned pc, unsigned reg) {
    for (unsigned k = pc - 1; k >= 1 && k < pc; k--) {
        if (k % 4 == 0) continue;                                  /* scheduling words */
        uint64_t j = MXW(k);
        int o = mx_decode(j);
        if (o < 0 || MXB(j, 0, 8) != reg) continue;
        const char *nm = mx_op_name[o];
        if (!strncmp(nm, "ST", 2) || strstr(nm, "SETP") || o == MXOP_SUST || o == MXOP_RED || o == MXOP_BRA ||
            o == MXOP_EXIT || o == MXOP_KIL || o == MXOP_SYNC || o == MXOP_BRK || o == MXOP_CONT ||
            o == MXOP_SSY || o == MXOP_PBK || o == MXOP_PCNT || o == MXOP_NOP || o == MXOP_BAR ||
            o == MXOP_MEMBAR || o == MXOP_DEPBAR) {
            continue;                 /* bits 0..7 are not a destination register */
        }
        unsigned w = MXB(j, 20, 14);
        return o == MXOP_MOV_cbuf && MXB(j, 34, 5) == 2 && w >= 72 && w < 88 && !(w & 1) ? (int)(w - 72) / 2 : -1;
    }
    return -1;
}

static void emit_image(Mx *e, unsigned pc, int op, uint64_t i) {
    /* type (bits 33..35): 0 1D, 1 buffer, 2 1D array, 3 2D, 4 2D array, 5 3D; .D (bit 52): typed, size in bits 20..22;
     * otherwise .P: the texture's own format, component mask in bits 20..23 */
    static const char *const ity[6] = {"1D", "Buffer", "1DArray", "2D", "2DArray", "3D"};
    static const uint16_t typed_fmt[7] = {0x8232, 0x8231, 0x8234, 0x8233, 0x8236, 0x823C, 0x8D70};   /* R8UI R8I R16UI R16I R32UI RG32UI RGBA32UI */
    unsigned ty = MXB(i, 33, 3), typed = MXB(i, 52, 1), szf = MXB(i, 20, 3), swz = MXB(i, 20, 4);
    unsigned off = MXB(i, 36, 13), r = MXB(i, 0, 8), cr = MXB(i, 8, 8);
    int ld = op == MXOP_SULD;
    const char *nm = ld ? "SULD" : "SUST";
    if (!MXB(i, 51, 1)) {                                     /* handle in register Rc (bits 39..46): the slot it was loaded from */
        int slot = handle_slot(e, pc, MXB(i, 39, 8));
        if (slot < 0) {
            mx_fail(e, ld ? "SULD (bindless)" : "SUST (bindless)",
                    "%s with an image handle in a register not loaded from an image slot", nm);
            return;
        }
        off = 72 + 2 * (unsigned)slot;
    }
    if (MXB(i, 49, 2)) { mx_fail(e, nm, "%s with clamp mode %u", nm, MXB(i, 49, 2)); return; }
    if (ty > 5 || (typed && (szf > 6 || MXB(i, 23, 1)))) { mx_fail(e, nm, "%s type %u size %u", nm, ty, szf); return; }
    if (off < 72 || (off & 1) || (off - 72) / 2 >= 8) { mx_fail(e, nm, "image handle at constant buffer word %u", off); return; }
    unsigned k = (off - 72) / 2;
    uint16_t fmt = typed ? typed_fmt[szf] : e->in->image_format[k];
    const char *coords;
    switch (ty) {
    case 0:
    case 1: coords = mx_S(e, "int(%s)", mx_X(e, cr)); break;
    case 2: coords = mx_S(e, "ivec2(int(%s), int(%s & 0xffffu))", mx_X(e, cr), mx_X(e, cr + 1)); break;
    case 3: coords = mx_S(e, "ivec2(int(%s), int(%s))", mx_X(e, cr), mx_X(e, cr + 1)); break;
    case 4: coords = mx_S(e, "ivec3(int(%s), int(%s), int(%s & 0xffffu))", mx_X(e, cr), mx_X(e, cr + 1), mx_X(e, cr + 2)); break;
    default: coords = mx_S(e, "ivec3(int(%s), int(%s), int(%s))", mx_X(e, cr), mx_X(e, cr + 1), mx_X(e, cr + 2)); break;
    }
    if ((e->images >> k & 1) && (e->image_type[k] != ty || e->image_fmt[k] != fmt)) { mx_fail(e, nm, "image %u used with two types or formats", k); return; }
    if (ld && !mx_img_qualifier(fmt, NULL)) { mx_fail(e, "SULD.P", "typeless image load from image %u whose format (0x%x) is not known", k, fmt); return; }
    e->images |= 1u << k;
    e->image_type[k] = (uint8_t)ty;
    e->image_fmt[k] = fmt;
    if (ld) e->images_read |= 1u << k;
    else e->images_written |= 1u << k;
    (void)ity;
    int cls = 0;
    mx_img_qualifier(fmt, &cls);                                 /* 0 float, 1 uint, 2 int */
    if (ld) {
        mx_emit(e, "%svec4 tv = imageLoad(mx_img%u, %s);", cls == 1 ? "u" : cls == 2 ? "i" : "", k, coords);
        if (typed) {
            unsigned n = szf == 5 ? 2 : szf == 6 ? 4 : 1;
            for (unsigned q = 0; q < n; q++) {
                if (r != 255) mx_emit(e, " %s = uint(tv[%u]);", mx_D(e, r + q), q);
            }
        } else {
            unsigned rr = r;
            if (!swz) { mx_fail(e, "SULD.P", "SULD with an empty component mask"); return; }
            for (unsigned q = 0; q < 4; q++) {
                if (!(swz >> q & 1)) continue;
                if (rr != 255) {
                    mx_emit(e, " %s = %s;", mx_D(e, rr), cls ? mx_S(e, "uint(tv[%u])", q) : mx_S(e, "U(tv[%u])", q));
                    rr++;
                }
            }
        }
    } else {
        const char *v[4] = {"0u", "0u", "0u", "0u"};
        unsigned n = typed ? (szf == 5 ? 2 : szf == 6 ? 4 : 1) : 4;
        if (!typed && swz != 15) { mx_fail(e, "SUST.P (partial)", "typeless image store with component mask %u", swz); return; }
        for (unsigned q = 0; q < n; q++) v[q] = mx_X(e, r == 255 ? 255 : r + q);
        if (cls == 0) mx_emit(e, "%simageStore(mx_img%u, %s, vec4(F(%s), F(%s), F(%s), F(%s)));", mx_kg(e), k, coords, v[0], v[1], v[2], v[3]);
        else mx_emit(e, "%simageStore(mx_img%u, %s, %svec4(%s, %s, %s, %s));", mx_kg(e), k, coords, cls == 1 ? "u" : "i", v[0], v[1], v[2], v[3]);
    }
}

int mx_emit_mem(Mx *e, unsigned pc, int op, uint64_t i) {
    const char *b;
    switch (op) {
    case MXOP_LDC: {
        unsigned cb = MXB(i, 36, 5), sz = MXB(i, 48, 3), mode = MXB(i, 44, 2), rd = MXB(i, 0, 8);
        int off = (int)(int16_t)MXB(i, 20, 16);
        if (mode != 0) { mx_fail(e, "LDC.IS", "LDC mode %u", mode); break; }
        if (cb == 0 && mx_c0_unbacked(e) && sz <= 5) {                     /* finding 124 */
            mx_emit(e, "%s = 0u;", DST);
            if (sz == 5) mx_emit(e, " %s = 0u;", mx_D(e, rd == 255 ? 255 : rd + 1));
            break;
        }
        e->cbufs |= 1u << cb;
        mx_emit(e, "uint ad = %s + 0x%08xu, w = c%u[ad >> 2];", A8, (uint32_t)off, cb);
        switch (sz) {
        case 0: mx_emit(e, " %s = bitfieldExtract(w, int((ad & 3u) * 8u), 8);", DST); break;
        case 1: mx_emit(e, " %s = uint(bitfieldExtract(int(w), int((ad & 3u) * 8u), 8));", DST); break;
        case 2: mx_emit(e, " %s = bitfieldExtract(w, int((ad & 2u) * 8u), 16);", DST); break;
        case 3: mx_emit(e, " %s = uint(bitfieldExtract(int(w), int((ad & 2u) * 8u), 16));", DST); break;
        case 4: mx_emit(e, " %s = w;", DST); break;
        case 5: mx_emit(e, " %s = w; %s = c%u[(ad >> 2) + 1u];", DST, mx_D(e, rd == 255 ? 255 : rd + 1), cb); break;
        default: mx_fail(e, "LDC", "LDC size %u", sz); break;
        }
        break;
    }
    case MXOP_ALD: {
        unsigned a = MXB(i, 20, 10), n = MXB(i, 47, 2) + 1, rd = MXB(i, 0, 8);
        if (MXB(i, 8, 8) != 255) { mx_fail(e, "ALD.indexed", "indexed attribute load"); break; }
        if (e->in->stage == MX_GEOMETRY) { mx_fail(e, "ALD (vertex array)", "attribute load in stage %d", e->in->stage); break; }
        if (mx_tess_stage(e)) {                     /* as suyu: vertex register bits 39..46; .P (31) a patch attribute, .O (32) the control stage's own outputs */
            const char *vx = mx_X(e, MXB(i, 39, 8));
            for (unsigned k = 0; k < n && !e->fail; k++) {
                unsigned ad = a + k * 4, c = (ad >> 2) & 3;
                const char *v;
                if (MXB(i, 31, 1)) v = mx_patch_attr(e, ad >> 2, 0);
                else if (MXB(i, 32, 1) && e->in->stage == MX_TESS_CONTROL) {      /* evaluation stage: .O names the control stage's outputs = its inputs (suyu ignores .O) */
                    if (ad >= 0x70 && ad < 0x80) v = mx_S(e, "U(gl_out[%s].gl_Position[%u])", vx, c);
                    else if (ad >= 0x80 && ad < 0x280) { e->out_attr |= 1u << ((ad - 0x80) >> 4); v = mx_S(e, "U(out_attr%u[%s][%u])", (ad - 0x80) >> 4, vx, c); }
                    else { mx_fail(e, "ALD.O", "read of output 0x%x", ad); break; }
                } else v = mx_attr_in(e, ad, vx);
                if (rd != 255 && !e->fail) mx_emit(e, " %s = %s;", mx_D(e, rd + k), v);
            }
            break;
        }
        for (unsigned k = 0; k < n; k++) {
            unsigned ad = a + k * 4;
            const char *v = MXB(i, 32, 1) && e->in->stage == MX_VERTEX && ad >= 0x80 && ad < 0x280
                          ? mx_S(e, "U(out_attr%u[%u])", (ad - 0x80) >> 4, (ad >> 2) & 3)
                          : mx_attr_in(e, ad, NULL);
            if (rd != 255) mx_emit(e, " %s = %s;", mx_D(e, rd + k), v);
        }
        break;
    }
    case MXOP_AST: {
        unsigned a = MXB(i, 20, 10), n = MXB(i, 47, 2) + 1, rs = MXB(i, 0, 8);
        if (MXB(i, 8, 8) != 255) { mx_fail(e, "AST.indexed", "indexed attribute store"); break; }
        if (MXB(i, 31, 1)) {                     /* patch attribute (tessellation control) */
            if (e->in->stage != MX_TESS_CONTROL) { mx_fail(e, "AST.P", "patch attribute store in stage %d", e->in->stage); break; }
            for (unsigned k = 0; k < n && !e->fail; k++) {
                const char *dst = mx_patch_attr(e, (a >> 2) + k, 1);
                if (!e->fail) mx_emit(e, " %s = F(%s);", dst, mx_X(e, rs == 255 ? 255 : rs + k));
            }
            break;
        }
        for (unsigned k = 0; k < n; k++) mx_attr_out(e, a + k * 4, mx_X(e, rs == 255 ? 255 : rs + k));
        break;
    }
    case MXOP_IPA: {
        unsigned a = MXB(i, 30, 8) * 4, mode = MXB(i, 54, 2);
        if (e->in->stage != MX_FRAGMENT) { mx_fail(e, "IPA", "IPA outside a fragment shader"); break; }
        if (MXB(i, 38, 1) && MXB(i, 8, 8) != 255) { mx_fail(e, "IPA.IDX", "indexed IPA"); break; }
        const char *v = mx_attr_in(e, a, 0);
        mx_emit(e, "float f = F(%s);", v);
        if (a >= 0x80 && a < 0x280) {
            unsigned n = (a - 0x80) >> 4, m = e->in->code[0x18 + n], eff = 0;
            for (int k = 0; k < 4; k++) if ((m >> (k * 2)) & 3) eff = (m >> (k * 2)) & 3;
            if (eff == 2 || eff == 0) mx_emit(e, " f *= gl_FragCoord.w;");      /* hardware IPA returns attribute / w; the shader multiplies by w */
        }
        if (mode == 1) mx_emit(e, " f *= F(%s);", R20);
        if (MXB(i, 51, 1)) mx_emit(e, " f = clamp(f, 0.0, 1.0);");
        mx_emit(e, " %s = U(f);", DST);
        break;
    }
    case MXOP_BAR: {                            /* BAR.SYNC 0 with immediate zero operands (suyu: the only form it translates) */
        if ((i & 0x0000009b00000000ull) != 0x0000008000000000ull || !MXB(i, 43, 1) || !MXB(i, 44, 1) || MXB(i, 8, 8) || MXB(i, 20, 12) || e->in->stage != MX_COMPUTE) {
            mx_fail(e, "BAR", "BAR form %016llx", (unsigned long long)i);
            break;
        }
        /* barrier() must be in uniform control flow: every thread of the work group at the same dynamic instance. In the
         * dispatcher the threads reach a BAR in different trips of the loop (7839: its second BAR after 2 or 3 cases), which is
         * undefined; an Arc A770 and a UHD 620 never finished the first frame with such stages (Intel's barrier is a real wait for the
         * group's other threads), AMD and NVIDIA got through. A BAR now parks its thread at the next case and leaves the dispatcher;
         * the barrier itself stands in a loop of a fixed count around it (the header in mx_translate), a thread that has exited
         * passes the remaining ones idle.
         * shortcut: a stage that also steps back keeps the old text (a BAR in a loop has no fixed count), 3 of the game's 15; give those a count when one hangs. */
        if (e->nbar && !e->has_back) {
            unsigned nx = pc + 1;
            if ((nx & 3) == 0) nx++;
            mx_emit(e, "{ mx_bar = true; pc = %uu; continue; }", nx);
        } else {
            mx_emit(e, "memoryBarrierShared(); memoryBarrierBuffer(); barrier();");
        }
        break;
    }
    case MXOP_ATOM:
    case MXOP_RED: {            /* global atomics (suyu's fields): ATOM d 0..7, b 20..27, size 49..51, op 52..55; RED b 0..7, size
                                 * 20..22, op 23..25; address register 8..15 + signed offset 28..47. Ops 0 add 1 min 2 max 3 inc 4 dec 5 and 6 or
                                 * 7 xor 8 exch 10 safe add; sizes 0 u32 1 s32 3 f32 (add only). Result = the old value. */
        int red = op == MXOP_RED;
        unsigned sz = red ? MXB(i, 20, 3) : MXB(i, 49, 3), aop = red ? MXB(i, 23, 3) : MXB(i, 52, 4);
        unsigned rd = red ? 255 : MXB(i, 0, 8), rb = red ? MXB(i, 0, 8) : MXB(i, 20, 8);
        int rel = (int)(MXB(i, 28, 20) << 12) >> 12;
        unsigned cls = sz == 0 ? 0 : sz == 1 ? 1 : sz == 3 ? 2 : 3;
        if (aop == 10) aop = 0;
        if (cls == 3 || aop > 8 || (cls == 2 && aop != 0)) { mx_fail(e, mx_op_name[op], "%s size %u op %u", mx_op_name[op], sz, aop); break; }
        if (MXB(i, 8, 8) == 255) { mx_fail(e, mx_op_name[op], "global atomic at an absolute address"); break; }
        e->uses_gmem = 1; e->uses_gstore = 1; e->gatom |= 1ull << (aop + 11 * cls);
        mx_emit(e, "uint old = 0u; %sold = mx_atom%u_%u(%s + 0x%08xu, %s);", mx_kg(e), cls, aop, A8, (uint32_t)rel, mx_X(e, rb));
        if (rd != 255) mx_emit(e, " %s = old;", mx_D(e, rd));
        break;
    }
    case MXOP_ATOMS: {                          /* shared-memory atomics: d 0..7, address register 8..15, b 20..27, size 28..29 (0 u32, 1 s32),
                                                 * word offset 30..51 (signed, x 4), op 52..55 as ATOM */
        unsigned sz = MXB(i, 28, 2), aop = MXB(i, 52, 4), rd = MXB(i, 0, 8), words = e->smem_words;
        int rel = (int)(MXB(i, 30, 22) << 10) >> 10;
        static const char *const fn[9] = {"atomicAdd", "atomicMin", "atomicMax", NULL, NULL, "atomicAnd", "atomicOr", "atomicXor", "atomicExchange"};
        if (aop == 10) aop = 0;
        if (sz > 1 || aop > 8 || !fn[aop] || (sz == 1 && (aop == 1 || aop == 2)) || e->in->stage != MX_COMPUTE || !words) {
            mx_fail(e, "ATOMS", "ATOMS size %u op %u", sz, aop);
            break;
        }
        e->uses_smem = 1;
        mx_emit(e, "uint ad = %s + 0x%08xu; uint old = %s(smem[min(ad >> 2, %uu)], %s);",
                MXB(i, 8, 8) == 255 ? "0u" : A8, (uint32_t)(rel * 4), fn[aop], words - 1, mx_X(e, MXB(i, 20, 8)));
        if (rd != 255) mx_emit(e, " %s = old;", mx_D(e, rd));
        break;
    }
    case MXOP_LDL:
    case MXOP_STL:
    case MXOP_LDS:
    case MXOP_STS: {       /* local memory (per invocation) and shared memory (per work group) */
        unsigned sz = MXB(i, 48, 3), r = MXB(i, 0, 8);
        int rel = (int)(MXB(i, 20, 24) << 8) >> 8, shared = op == MXOP_LDS || op == MXOP_STS, ld = op == MXOP_LDL || op == MXOP_LDS;
        unsigned words = shared ? e->smem_words : e->lmem_words;
        const char *arr = shared ? "smem" : "lmem";
        if (shared && e->in->stage != MX_COMPUTE) { mx_fail(e, mx_op_name[op], "shared memory outside a compute shader"); break; }
        if (!words) { mx_fail(e, mx_op_name[op], "%s memory access but the program declares none", shared ? "shared" : "local"); break; }
        if (shared) e->uses_smem = 1;
        else e->uses_lmem = 1;
        const char *ad = MXB(i, 8, 8) == 255 ? mx_S(e, "0x%08xu", MXB(i, 20, 24)) : mx_S(e, "(%s + 0x%08xu)", A8, (uint32_t)rel);
        mx_emit(e, "uint ad = %s;", ad);
        if (sz < 4) {                                              /* 8 / 16 bits, zero or sign extended; a store replaces only those bits */
            unsigned bits = sz < 2 ? 8 : 16;
            const char *sh = sz < 2 ? "int((ad & 3u) * 8u)" : "int((ad & 2u) * 8u)", *idx = mx_S(e, "min(ad >> 2, %uu)", words - 1);
            if (ld) {
                if (r != 255) {
                    mx_emit(e, " uint w = ad < %uu ? %s[%s] : 0u; %s = %s;", words * 4, arr, idx, mx_D(e, r),
                            sz & 1 ? mx_S(e, "uint(bitfieldExtract(int(w), %s, %u))", sh, bits) : mx_S(e, "bitfieldExtract(w, %s, %u)", sh, bits));
                }
            } else if (shared) {                                   /* lanes storing neighbouring bytes of one word at once: atomics, a read-modify-write loses all but one */
                mx_emit(e, " if (ad < %uu) { uint m = 0x%xu << %s; atomicAnd(smem[%s], ~m); atomicOr(smem[%s], (%s << %s) & m); }",
                        words * 4, (1u << bits) - 1, sh, idx, idx, mx_X(e, r), sh);
            } else {
                mx_emit(e, " if (ad < %uu) %s[%s] = bitfieldInsert(%s[%s], %s, %s, %u);", words * 4, arr, idx, arr, idx, mx_X(e, r), sh, bits);
            }
            break;
        }
        unsigned n = sz == 4 ? 1 : sz == 5 ? 2 : sz == 6 ? 4 : 0;
        if (!n) { mx_fail(e, mx_op_name[op], "size %u", sz); break; }
        for (unsigned k = 0; k < n; k++) {
            const char *idx = mx_S(e, "min((ad >> 2) + %uu, %uu)", k, words - 1);
            if (ld) { if (r != 255) mx_emit(e, " %s = ad + %uu < %uu ? %s[%s] : 0u;", mx_D(e, r + k), k * 4, words * 4, arr, idx); }
            else mx_emit(e, " if (ad + %uu < %uu) %s[%s] = %s;", k * 4, words * 4, arr, idx, mx_X(e, r == 255 ? 255 : r + k));
        }
        break;
    }
    case MXOP_LEA_lo_reg:
    case MXOP_LEA_lo_cbuf:
    case MXOP_LEA_lo_imm:         /* base + (+-offset << scale) */
        if (MXB(i, 46, 1) || MXB(i, 47, 1) || MXB(i, 48, 3) != 7) {
            mx_fail(e, "LEA.LO X/CC/P", "LEA.LO with extend, condition code or predicate output");
            break;
        }
        b = op == MXOP_LEA_lo_reg ? R20 : op == MXOP_LEA_lo_cbuf ? mx_CB(e, i) : mx_I20(e, i);
        mx_emit(e, "%s = %s + ((%s%s) << %uu);", DST, b, MXB(i, 45, 1) ? "-" : "", A8, MXB(i, 39, 5));
        break;
    case MXOP_LEA_hi_reg:
    case MXOP_LEA_hi_cbuf: {          /* base + low word of ((+-(hi:lo)) >> (32 - scale)) */
        int cbuf = op == MXOP_LEA_hi_cbuf;
        unsigned scale = cbuf ? MXB(i, 51, 5) : MXB(i, 28, 5), neg = cbuf ? MXB(i, 56, 1) : MXB(i, 37, 1), x = cbuf ? MXB(i, 57, 1) : MXB(i, 38, 1);
        if (x || MXB(i, 47, 1) || MXB(i, 48, 3) != 7) {
            mx_fail(e, "LEA.HI X/CC/P", "LEA.HI with extend, condition code or predicate output");
            break;
        }
        b = cbuf ? mx_CB(e, i) : R20;
        mx_emit(e, "uint64_t lo = packUint2x32(uvec2(%s, %s));%s %s = %s + unpackUint2x32(lo >> %uu).x;", A8, R39, neg ? " lo = ~lo + 1ul;" : "", DST, b, 32 - scale);
        break;
    }
    case MXOP_SULD:
    case MXOP_SUST:
        emit_image(e, pc, op, i);
        break;
    case MXOP_LDG:
    case MXOP_STG: {
        unsigned sz = MXB(i, 48, 3), r = MXB(i, 0, 8);
        int rel = (int)(MXB(i, 20, 24) << 8) >> 8, ld = op == MXOP_LDG;
        if (MXB(i, 8, 8) == 255) { mx_fail(e, ld ? "LDG (absolute)" : "STG (absolute)", "global memory access at an absolute address"); break; }
        e->uses_gmem = 1;
        mx_emit(e, "uint ad = %s + 0x%08xu;", A8, (uint32_t)rel);      /* .E: the high word of the address is not needed (tagged 32-bit addresses) */
        if (sz < 4) {
            static const char *const fm[4] = {
                "bitfieldExtract(w, int((ad & 3u) * 8u), 8)", "uint(bitfieldExtract(int(w), int((ad & 3u) * 8u), 8))",
                "bitfieldExtract(w, int((ad & 2u) * 8u), 16)", "uint(bitfieldExtract(int(w), int((ad & 2u) * 8u), 16))"
            };
            if (!ld) {                                             /* replaces 8 or 16 bits of the word (not atomic, like the hardware's byte store seen through 32-bit blocks) */
                e->uses_gstore = 1;
                mx_emit(e, " %smx_stg(ad, bitfieldInsert(mx_ldg(ad), %s, %s, %u));",
                        mx_kg(e), mx_X(e, r), sz < 2 ? "int((ad & 3u) * 8u)" : "int((ad & 2u) * 8u)", sz < 2 ? 8u : 16u);
                break;
            }
            mx_emit(e, " uint w = mx_ldg(ad); %s = %s;", DST, fm[sz]);
            break;
        }
        unsigned n = sz == 4 ? 1 : sz == 5 ? 2 : 4;
        for (unsigned k = 0; k < n; k++) {
            if (ld) {
                if (r != 255) mx_emit(e, " %s = mx_ldg(ad + %uu);", mx_D(e, r + k), k * 4);
            } else {
                e->uses_gstore = 1;
                mx_emit(e, " %smx_stg(ad + %uu, %s);", mx_kg(e), k * 4, mx_X(e, r == 255 ? 255 : r + k));
            }
        }
        break;
    }
    case MXOP_KIL:
        if (e->in->stage != MX_FRAGMENT) { mx_fail(e, "KIL", "KIL outside a fragment shader"); break; }
        /* a flag, discarded after the dispatcher (ScarletNX PR #512, kirikae #48: a pixel demoted inside the loop, the
         * quad's others still in it, hung the GPU; Vulkan's discard only demotes). The killed pixel runs on to EXIT as
         * on Maxwell (KIL only marks it): the quad's later SHFL / FSWZADD reads from it (the light-mask words, derivatives) see the
         * values it computes. Its stores are suppressed from here on (kg), as a helper invocation's are, and its outputs
         * discarded after the loop. A stage without a dispatcher (so without a fragment SHFL) discards at the KIL: glslang
         * makes that a demote, the pixel runs on as a helper. */
        if (e->any_jump) { e->uses_kill = 1; mx_emit(e, "if (%s) mx_kill = true;", mx_FLOW(e, MXB(i, 0, 5))); }
        else mx_emit(e, "if (%s) discard;", mx_FLOW(e, MXB(i, 0, 5)));
        break;
    default:
        return 0;
    }
    return 1;
}
