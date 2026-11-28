#include "mx_internal.h"

static const char *const k_prelude =
    "#define F(x) uintBitsToFloat(x)\n#define U(x) floatBitsToUint(x)\n"
    "bool cz = false, cs = false, ccf = false, cov = false;\n"
    "vec2 H(uint r, uint s) { vec2 v = unpackHalf2x16(r); return s == 0u ? v : s == 1u ? vec2(F(r)) : s == 2u ? v.xx : v.yy; }\n"
    "uint HM(uint d, vec2 v, uint m) { uint p = packHalf2x16(v); return m == 0u ? p : m == 1u ? U(v.x) : m == 2u ? ((d & 0xffff0000u) | (p & 0xffffu)) : ((d & 0xffffu) | (p & 0xffff0000u)); }\n"
    "uint mx_addc(uint a, uint b, uint ci) { uint c1, c2; uint r = uaddCarry(a, b, c1); r = uaddCarry(r, ci, c2); cz = r == 0u; cs = int(r) < 0; ccf = (c1 | c2) != 0u; cov = (((a ^ r) & (b ^ r)) >> 31) != 0u; return r; }\n"
    "uint mx_bfe(uint base, uint ctl, bool sgn) { uint off = ctl & 255u, cnt = (ctl >> 8) & 255u;\n"
    "  if (cnt == 0u) return 0u;\n"
    "  if (off >= 32u) return sgn && int(base) < 0 ? 0xffffffffu : 0u;\n"
    "  if (off + cnt >= 32u) return sgn ? uint(int(base) >> off) : base >> off;\n"
    "  return sgn ? uint(bitfieldExtract(int(base), int(off), int(cnt))) : bitfieldExtract(base, int(off), int(cnt)); }\n"
    "uint mx_bfi(uint base, uint ins, uint ctl) { uint off = ctl & 255u, cnt = (ctl >> 8) & 255u;\n"
    "  if (off >= 32u || cnt == 0u) return base; cnt = min(cnt, 32u - off); return bitfieldInsert(base, ins, int(off), int(cnt)); }\n"
    "uint mx_f2i(float f, uint kind) {   /* kind: 0 u32, 1 s32, 2 u16, 3 s16; NaN -> 0 */\n"
    "  if (isnan(f)) return 0u;\n"
    "  if (kind == 1u) return f >= 2147483648.0 ? 0x7fffffffu : f <= -2147483648.0 ? 0x80000000u : uint(int(f));\n"
    "  if (kind == 0u) return f >= 4294967296.0 ? 0xffffffffu : f <= 0.0 ? 0u : uint(f);\n"
    "  if (kind == 3u) return uint(int(clamp(f, -32768.0, 32767.0)));\n"
    "  return uint(clamp(f, 0.0, 65535.0)); }\n";

static void emit_stage_io(Mx *h, Mx *e, int vk, const char *set0, const char *set1) {
    const MxIn *in = e->in;
    if (mx_tess_stage(e)) {                    /* input arrays; the control stage's outputs are arrays too */
        if (in->stage == MX_TESS_CONTROL) mx_emit(h, "layout(vertices = %u) out;\n", in->code[0x0b] ? in->code[0x0b] : 1u);
        else mx_emit(h, "layout(%s, %s, %s%s) in;\n", in->tess_prim == 7 ? "quads" : in->tess_prim == 4 ? "triangles" : "isolines",
                     in->tess_spacing == 0x8e7b ? "fractional_odd_spacing" : in->tess_spacing == 0x8e7c ? "fractional_even_spacing" : "equal_spacing",
                     in->tess_order == 0x900 ? "cw" : "ccw", in->tess_point ? ", point_mode" : "");
        /* the built-in blocks match the neighbours' exactly (VUID-RuntimeSpirv-OpVariable-08746): the vertex stage's output block is
         * {gl_Position, gl_PointSize}; this control stage writes only gl_Position. shortcut: a vertex stage that also writes clip
         * distances does not match; upgrade if a tessellated program's vertex stage has them. */
        if (in->stage == MX_TESS_CONTROL) mx_emit(h, "in gl_PerVertex { vec4 gl_Position; float gl_PointSize; } gl_in[gl_MaxPatchVertices];\nout gl_PerVertex { vec4 gl_Position; } gl_out[];\n");
        else mx_emit(h, "in gl_PerVertex { vec4 gl_Position; } gl_in[gl_MaxPatchVertices];\n");
        for (unsigned n = 0; n < 32; n++) if (e->in_attr >> n & 1) mx_emit(h, "layout(location = %u) in vec4 in_attr%u[];\n", n, n);
        if (in->stage == MX_TESS_CONTROL) for (unsigned n = 0; n < 32; n++) if (e->out_attr >> n & 1) mx_emit(h, "layout(location = %u) out vec4 out_attr%u[];\n", n, n);
    }
    if (in->stage == MX_VERTEX || in->stage == MX_TESS_EVAL) {
        int nclip = 0;
        for (int k = 0; k < 8; k++) if (e->clip_out >> k & 1) nclip = k + 1;
        mx_emit(h, "out gl_PerVertex { vec4 gl_Position; float gl_PointSize;");
        if (nclip && mx_vk_clip(in) != 2) mx_emit(h, " float gl_ClipDistance[%d];", nclip);
        mx_emit(h, " };\n");
        if (nclip && mx_vk_clip(in) == 2) mx_emit(h, "float mx_clip[8];\n");      /* round 17: see mx_vk_clip */
        {   /* The position is declared invariant (WT_VK_INVARIANT=0 off, =2 also precise): two programs that draw the same mesh,
             * a depth pass and a colour pass with a depth test for equality, must give bit-equal depths. Without it,
             * stages run as blocks in order (no dispatcher between the sums) lost a third of the goo's colour fragments on RADV. */
            static int inv = -1;
            if (inv < 0) inv = getenv("WT_VK_INVARIANT") ? atoi(getenv("WT_VK_INVARIANT")) : 1;
            if (vk && inv) mx_emit(h, "invariant gl_Position;\n");
            if (vk && inv >= 2) mx_emit(h, "precise gl_Position;\n");
        }
        for (unsigned n = 0; n < 32 && in->stage == MX_VERTEX; n++)
            if (e->in_attr >> n & 1) mx_emit(h, "layout(location = %u) in %s in_attr%u;\n", n, in->int_attrs >> n & 1 ? (in->sint_attrs >> n & 1 ? "ivec4" : "uvec4") : "vec4", n);
        for (unsigned n = 0; n < 32; n++) if (e->out_attr >> n & 1) mx_emit(h, "layout(location = %u) out vec4 out_attr%u;\n", n, n);
    } else if (in->stage == MX_FRAGMENT) {
        uint32_t omap;
        memcpy(&omap, in->code + 0x48, 4);
        for (unsigned n = 0; n < 32; n++) {
            if (!(e->in_attr >> n & 1)) continue;
            unsigned m = in->code[0x18 + n], eff = 0;
            for (int k = 0; k < 4; k++) if ((m >> (k * 2)) & 3) eff = (m >> (k * 2)) & 3;
            mx_emit(h, "layout(location = %u) %sin vec4 in_attr%u;\n", n, eff == 1 ? "flat " : eff == 3 ? "noperspective " : "", n);
        }
        for (unsigned n = 0; n < 8; n++) if ((omap >> (n * 4)) & 15) mx_emit(h, "layout(location = %u) out vec4 frag%u;\n", n, n);
        if (e->uses_alpha) {
            if (!vk) mx_emit(h, "layout(location = 0) uniform uvec2 mx_alpha;\n");
            mx_emit(h, "bool mx_alpha_ok(float a) { uint f = mx_alpha.x; float r = F(mx_alpha.y);\n"
                       "  return f == 0u || f >= 8u ? true : f == 1u ? false : f == 2u ? a < r : f == 3u ? a == r : f == 4u ? a <= r : f == 5u ? a > r : f == 6u ? a != r : a >= r; }\n");
        }
    }
    if (in->stage == MX_COMPUTE) {
        mx_emit(h, "layout(local_size_x = %u, local_size_y = %u, local_size_z = %u) in;\n",
                in->local_size[0] ? in->local_size[0] : 1, in->local_size[1] ? in->local_size[1] : 1, in->local_size[2] ? in->local_size[2] : 1);
        if (e->uses_smem) mx_emit(h, "shared uint smem[%u];\n", e->smem_words);
    }
    for (unsigned k = 0; k < 8; k++) {
        static const char *const ity[6] = {"1D", "Buffer", "1DArray", "2D", "2DArray", "3D"};
        int cls = 0;
        if (!(e->images >> k & 1)) continue;
        const char *q = mx_img_qualifier(e->image_fmt[k], &cls);
        mx_emit(h, "layout(%sbinding = %u%s%s) uniform %s%simage%s mx_img%u;\n", set1, in->image_base + k, q ? ", " : "", q ? q : "",
                !(e->images_read >> k & 1) ? "writeonly " : "", cls == 1 ? "u" : cls == 2 ? "i" : "", ity[e->image_type[k]], k);
    }
    if (e->uses_lmem) mx_emit(h, "uint lmem[%u];\n", e->lmem_words);
    for (unsigned k = 0; k < 16; k++) if (e->ssbos >> k & 1) mx_emit(h, "layout(std430, %sbinding = %u) %sbuffer SB%u { uint s%u[]; };\n", set0, in->ssbo_base + k, e->uses_gstore ? "" : "readonly ", k, k);
    if (e->uses_gstore && in->track_writes) mx_emit(h, "layout(std430, %sbinding = %u) buffer WM { uint mx_wm; };\n", set0, in->wmask_binding);
}

static void emit_mem_helpers(Mx *h, Mx *e) {
    const MxIn *in = e->in;
    if (e->uses_gmem) {
        mx_emit(h, "uint mx_ldg(uint ad) { uint o = (ad & 0x07ffffffu) >> 2; switch (ad >> 27) {\n");
        for (unsigned k = 0; k < 16; k++) if (e->ssbos >> k & 1) mx_emit(h, " case %uu: return s%u[o];\n", k + 1, k);
        for (unsigned k = 0; k < 15; k++) if (e->gubos >> k & 1) mx_emit(h, " case %uu: return c%u[o];\n", 17 + k, 3 + k);
        mx_emit(h, " } return 0u; }\n");
    }
    if (e->uses_gstore) {
        mx_emit(h, "void mx_stg(uint ad, uint v) { uint o = (ad & 0x07ffffffu) >> 2; switch (ad >> 27) {\n");
        for (unsigned k = 0; k < 16; k++) if (e->ssbos >> k & 1) mx_emit(h, " case %uu: s%u[o] = v;%s break;\n", k + 1, k, in->track_writes ? mx_S(e, " atomicOr(mx_wm, %uu);", 1u << k) : "");
        mx_emit(h, " } }\n");
    }
    for (unsigned bit = 0; bit < 33; bit++) {               /* global atomics: one function per op and class, the atomic on the block itself */
        if (!(e->gatom >> bit & 1)) continue;
        unsigned aop = bit % 11, cls = bit / 11;
        static const char *const direct[9] = {"atomicAdd", "atomicMin", "atomicMax", NULL, NULL, "atomicAnd", "atomicOr", "atomicXor", "atomicExchange"};
        const char *dfn = cls == 2 || (cls == 1 && (aop == 1 || aop == 2)) ? NULL : direct[aop];
        const char *expr = cls == 2 ? "U(F(ov) + F(v))" : aop == 1 ? "uint(min(int(ov), int(v)))" : aop == 2 ? "uint(max(int(ov), int(v)))" : aop == 3 ? "ov >= v ? 0u : ov + 1u" : "(ov == 0u || ov > v) ? v : ov - 1u";
        mx_emit(h, "uint mx_atom%u_%u(uint ad, uint v) { uint o = (ad & 0x07ffffffu) >> 2; switch (ad >> 27) {\n", cls, aop);
        for (unsigned k = 0; k < 16; k++) {
            if (!(e->ssbos >> k & 1)) continue;
            const char *wm = in->track_writes ? mx_S(e, " atomicOr(mx_wm, %uu);", 1u << k) : "";
            if (dfn) mx_emit(h, " case %uu: {%s return %s(s%u[o], v); }\n", k + 1, wm, dfn, k);
            else mx_emit(h, " case %uu: {%s uint ov = s%u[o]; for (;;) { uint nv = %s, r = atomicCompSwap(s%u[o], ov, nv); if (r == ov) return ov; ov = r; } }\n", k + 1, wm, k, expr, k);
        }
        mx_emit(h, " } return 0u; }\n");
    }
}

char *mx_assemble_shader(Mx *e, uint32_t *out_pv, int *out_ploc) {
    Mx h;
    memset(&h, 0, sizeof h);
    const MxIn *in = e->in;
    h.in = in;
    if (in->stage == MX_VERTEX || mx_tess_stage(e)) e->out_attr |= in->force_out;      /* declared and set to (0, 0, 0, 1) below */
    const int vk = in->target == 1;
    const char *set0 = vk ? "set = 0, " : "", *set1 = vk ? "set = 1, " : "";
    /* SignedZeroInfNanPreserve: without it AMD's Windows driver may assume no NaN / Inf and fold away the isnan and
     * zero checks that model Maxwell (FMZ, saturate, NaN compares); an Inf / NaN pixel then reaches the bloom as a white blob */
    if (vk) mx_emit(&h, "#version 460\n#extension GL_ARB_gpu_shader_int64 : enable\n#extension GL_EXT_texture_shadow_lod : enable\n"
                        "#extension GL_EXT_spirv_intrinsics : require\nspirv_execution_mode(extensions = [\"SPV_KHR_float_controls\"], capabilities = [4466], 4461, 32);\n");
    else mx_emit(&h, "#version 460 compatibility\n#extension GL_ARB_bindless_texture : require\n#extension GL_NV_gpu_shader5 : enable\n#extension GL_ARB_gpu_shader_int64 : enable\n"
                     "#extension GL_ARB_shader_ballot : enable\n#extension GL_ARB_shader_group_vote : enable\n#extension GL_EXT_texture_shadow_lod : enable\n");
    if (e->uses_layer_out || e->uses_vp_out) mx_emit(&h, "#extension GL_ARB_shader_viewport_layer_array : require\n");
    if (vk && e->uses_sg) mx_emit(&h, "#extension GL_KHR_shader_subgroup_basic : require\n#extension GL_KHR_shader_subgroup_ballot : require\n#extension GL_KHR_shader_subgroup_shuffle : require\n");
    if (vk && e->uses_quad) mx_emit(&h, "#extension GL_KHR_shader_subgroup_basic : require\n#extension GL_KHR_shader_subgroup_vote : require\n#extension GL_KHR_shader_subgroup_arithmetic : require\n");
    mx_emit(&h, "%s", k_prelude);
    if (e->uses_quad) {                      /* the values of the three other lanes of this quad (x across, y down, z diagonal). Derivatives, not subgroup
                                              * quad swaps (green on an RX 6700 XT, ): 16-bit halves as floats, so the differences are exact for any bits.
                                              * mx_qneed: the snapshot bits a shuffle case reads. */
        mx_emit(&h, "uvec3 mx_quad3(uint v) { vec2 h = vec2(float(v & 0xffffu), float(v >> 16)), sx = vec2((uint(gl_FragCoord.x) & 1u) != 0u ? -1.0 : 1.0), sy = vec2((uint(gl_FragCoord.y) & 1u) != 0u ? -1.0 : 1.0);\n"
                    " vec2 x = h + sx * dFdxFine(h), y = h + sy * dFdyFine(h), d = x + sy * dFdyFine(x);\n"
                    " return uvec3(uint(x.x + 0.5) | uint(x.y + 0.5) << 16, uint(y.x + 0.5) | uint(y.y + 0.5) << 16, uint(d.x + 0.5) | uint(d.y + 0.5) << 16); }\n"
                    "uint mx_qneed(uint p) { switch (p) {");
        for (int k = 0; k < e->nqcase; k++) if (e->qcase_mask[k]) mx_emit(&h, " case %uu: return 0x%xu;", e->qcase_pc[k], e->qcase_mask[k]);
        mx_emit(&h, " default: return 0u; } }\n");
    }
    if (vk && in->stage == MX_FRAGMENT && in->screen_scale && e->uses_fcs) mx_emit(&h, "layout(push_constant) uniform MXPC { uvec2 mx_alpha; float mx_point_size; float mx_fcs; float mx_fcs_y; };\n");
    else if (vk && (in->stage == MX_VERTEX || (in->stage == MX_FRAGMENT && e->uses_alpha))) mx_emit(&h, "layout(push_constant) uniform MXPC { uvec2 mx_alpha; float mx_point_size; };\n");
    /* a fetch from an image of the game's own size (a pattern) at the game's pixel position masked by
     * that size is the screen-door dither: it takes the image's pixel instead, so the dots are the picture's pixels at any
     * scale. Draws that sample a screen image keep mx_fcs (resolve_sampler's own-pixels rule cannot reach them). */
    if (vk && e->uses_tf && in->stage == MX_FRAGMENT && in->screen_scale && e->uses_fcs) mx_emit(&h, "ivec2 mx_tf(ivec2 p, ivec2 real, uint gw, uint gh) { ivec2 g = ivec2(int(gw), int(gh)), m = real - 1;\n"
        "  if (g.x <= 0 || g.y <= 0 || g == real) return (real & m) == ivec2(0) && p == (ivec2(int(gl_FragCoord[0] * mx_fcs), int(gl_FragCoord[1] * mx_fcs_y)) & m) ? ivec2(gl_FragCoord.xy) & m : p;\n"
        "  return ivec2(floor((vec2(p) + 0.5) * vec2(real) / vec2(g))); }\n");
    else if (vk && e->uses_tf) mx_emit(&h, "ivec2 mx_tf(ivec2 p, ivec2 real, uint gw, uint gh) { ivec2 g = ivec2(int(gw), int(gh)); return (g.x <= 0 || g.y <= 0 || g == real) ? p : ivec2(floor((vec2(p) + 0.5) * vec2(real) / vec2(g))); }\n");
    if (vk && in->stage == MX_VERTEX) mx_emit(&h, "float mx_psize;\n");
    for (int k = 0; vk && k < e->nsmp; k++) mx_emit(&h, "layout(set = 1, binding = %u) uniform %s mx_t%u_%s;\n", (unsigned)e->smp[k].binding, e->smp[k].type, (unsigned)e->smp[k].unit, e->smp[k].type);
    for (unsigned n = 0; n < 18; n++) if (e->cbufs >> n & 1) mx_emit(&h, "layout(std430, %sbinding = %u) readonly buffer CB%u { uint c%u[]; };\n", set0, in->binding_base + n, n, n);
    emit_stage_io(&h, e, vk, set0, set1);
    emit_mem_helpers(&h, e);
    /* Motion vectors (MxIn.prev_cbufs): the code becomes mx_body(), and a copy that reads last frame's blocks runs first. A stage
     * that stores would store twice, so it gets no copy. */
    uint32_t pv = vk && in->stage == MX_VERTEX && !e->uses_gstore ? in->prev_cbufs & e->cbufs & 0x3fff8u : 0;
    int ploc = 0;
    while (ploc < 32 && (e->out_attr >> ploc & 1)) ploc++;
    if (ploc == 32) pv = 0;
    for (unsigned n = 3; n < 18; n++) if (pv >> n & 1) mx_emit(&h, "layout(std430, set = 0, binding = %u) readonly buffer PB%u { uint mxp%u[]; };\n", in->prev_base + n, n, n);
    if (pv) mx_emit(&h, "layout(location = %d) out vec4 mx_prev;\n", ploc);
    size_t body_at = h.len;
    mx_emit(&h, pv ? "void mx_body() {\n" : "void main() {\n");
    if (in->stage == MX_TESS_CONTROL) for (unsigned n = 0; n < 32; n++) if (e->out_attr >> n & 1) mx_emit(&h, " out_attr%u[gl_InvocationID] = vec4(0.0, 0.0, 0.0, 1.0);\n", n);
    if (in->stage == MX_VERTEX || in->stage == MX_TESS_EVAL) {
        mx_emit(&h, " gl_Position = vec4(0.0, 0.0, 0.0, 1.0);\n");
        if (vk && in->stage == MX_VERTEX) mx_emit(&h, " gl_PointSize = mx_point_size;\n");
        if (vk && mx_vk_clip(in) == 1) for (int k = 0; k < 8; k++) if (e->clip_out >> k & 1 || (e->clip_out >> k) > 1) mx_emit(&h, " gl_ClipDistance[%d] = 0.0;\n", k);      /* round 17: every declared element */
        for (unsigned n = 0; n < 32; n++) if (e->out_attr >> n & 1) mx_emit(&h, " out_attr%u = vec4(0.0, 0.0, 0.0, 1.0);\n", n);
    }
    int any = 0;
    for (unsigned r = 0; r < 255; r++) if (e->regs[r]) { mx_emit(&h, "%s r%u = 0u", any ? "," : " uint", r); any = 1; }
    mx_emit(&h, "%s uint rz = 0u;\n", any ? ";\n" : "");
    any = 0;
    for (unsigned p = 0; p < 7; p++) if (e->preds[p]) { mx_emit(&h, "%s p%u = false", any ? "," : " bool", p); any = 1; }
    if (any) mx_emit(&h, ";\n");
    if (e->uses_guard) mx_emit(&h, " uint mx_back = 0u;\n");
    if (e->uses_kill || in->stage == MX_FRAGMENT) mx_emit(&h, " bool mx_kill = false;\n");
    if (e->uses_spun) mx_emit(&h, " bool mx_spun = false;\n");
    /* every way out of the dispatcher (EXIT, KIL, the loop limit, a pc no case has) sets pc = 0 and leaves through the
     * loop's own exit; the outputs, the alpha test and KIL's discard happen once, after it. No return or discard inside the loop:
     * a quad whose pixels left it at different points hung NVIDIA's (kirikae #48) and AMD's (ScarletNX #512) Windows drivers. */
    /* with a fragment SHFL the loop is wave-uniform: a pixel that reached EXIT, or was killed, stays in it with its registers
     * frozen while a quad mate still runs, as a Maxwell thread's registers stay readable; the header takes the snapshot of every
     * shuffled register's three neighbours when any lane of the wave is about to shuffle, with all four lanes of each quad present. */
    if (e->seq && e->uses_quad) {             /* blocks in order: the snapshots are taken between them */
        mx_emit(&h, " uint pc = 1u;\n");
        for (unsigned r = 0; r < 256; r++) if (e->qidx[r]) mx_emit(&h, " uvec3 mq_r%u = uvec3(0u);\n", r);
    } else if (e->any_jump && e->uses_quad) {
        mx_emit(&h, " uint pc = 1u;\n while (subgroupAny(pc != 0u)) {\n  uint mq_need = subgroupOr(mx_qneed(pc));\n");
        for (unsigned r = 0; r < 256; r++) if (e->qidx[r]) {
            if (e->qidx[r] <= 32) mx_emit(&h, "  uvec3 mq_r%u = uvec3(0u); if ((mq_need & 0x%xu) != 0u) mq_r%u = mx_quad3(r%u);\n", r, 1u << (e->qidx[r] - 1), r, r);
            else mx_emit(&h, "  uvec3 mq_r%u = mx_quad3(r%u);\n", r, r);
        }
        mx_emit(&h, "  switch (pc) {\n");
    } else if (e->nbar && !e->has_back) {        /* see MXOP_BAR */
        mx_emit(&h, " uint pc = 1u; bool mx_bar = false;\n for (uint mx_b = 0u; mx_b <= %uu; mx_b++) {\n  if (mx_b != 0u) { memoryBarrierShared(); memoryBarrierBuffer(); barrier(); }\n  mx_bar = false;\n  while (pc != 0u && !mx_bar) { switch (pc) {\n", (unsigned)e->nbar);
    } else if (e->any_jump) {
        mx_emit(&h, e->seq ? " uint pc = 1u;\n" : " uint pc = 1u;\n while (pc != 0u) { switch (pc) {\n");
    }
    size_t need = h.len + e->len + strlen(e->exitcode) + 512;
    char *res = malloc(need);
    memcpy(res, h.s, h.len);
    memcpy(res + h.len, e->s, e->len);
    size_t n = h.len + e->len;
    if (e->any_jump) {
        n += (size_t)sprintf(res + n, "%s\n%s %s%s\n%s}\n",
                             e->seq ? " pc = 0u; } while (false);" : e->nbar && !e->has_back ? " default: pc = 0u; continue;\n } } }" : " default: pc = 0u; continue;\n } }",
                             e->uses_kill ? " if (mx_kill) discard; else {" : "",
                             e->exitcode,
                             e->uses_kill ? " }" : "",
                             e->uses_spun ? " if (mx_spun) frag0 = vec4(1.0, 0.0, 1.0, 1.0);\n" : "");
    } else {
        n += (size_t)sprintf(res + n, "%s %s%s\n}\n",
                             e->uses_kill ? " if (mx_kill) discard; else {" : "",
                             e->exitcode,
                             e->uses_kill ? " }" : "");
    }
    res[n] = 0;
    if (pv) {                                 /* the copy: cN[ becomes mxpN[ for the chosen buffers; mx_body() then sets every output again */
        const char *b = res + body_at + strlen("void mx_body() {\n");
        char *r2 = malloc(4 * n + 256), *q = r2;      /* (a 'c' may become "mxp") */
        memcpy(q, res, n);
        q += n;
        q += sprintf(q, "void mx_body_prev() {\n");
        for (; *b; b++) {
            char *end;
            unsigned long cb = *b == 'c' && !isalnum((unsigned char)b[-1]) && b[-1] != '_' && isdigit((unsigned char)b[1]) ? strtoul(b + 1, &end, 10) : 99;
            if (cb < 18 && *end == '[' && (pv >> cb & 1)) { memcpy(q, "mxp", 3); q += 3; }
            else *q++ = *b;
        }
        q += sprintf(q, "void main() {\n mx_body_prev();\n mx_prev = gl_Position;\n mx_body();\n}\n");
        free(res);
        res = r2;
    }
    *out_pv = pv;
    *out_ploc = ploc;
    free(h.s);
    return res;
}
