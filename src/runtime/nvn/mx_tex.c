#include "mx_internal.h"

static int tex_unit(Mx *e, uint64_t i) {
    unsigned off = MXB(i, 36, 13);
    if (off < 8 || (off & 1) || (off - 8) / 2 >= 32) {
        mx_fail(e, "texture handle", "texture handle at constant buffer word %u", off);
        return -1;
    }
    e->cbufs |= 4;
    e->tex_units |= 1u << ((off - 8) / 2);
    return (int)(off - 8) / 2;
}

/* sampler of the given GLSL base type ("2D", "2DArray", "Cube", ...) for a bound unit */
static const char *SMP(Mx *e, int unit, const char *base, int shadow) {
    const char *pre = "";
    if (!shadow && (e->in->int_tex >> unit & 1)) pre = (e->in->sint_tex >> unit & 1) ? "i" : "u";
    if (e->in->target == 1) {                /* Vulkan: a named sampler per (unit, type), declared in the header from e->smp */
        char type[24];
        int k, same_unit = 0;
        snprintf(type, sizeof type, "%ssampler%s%s", pre, base, shadow ? "Shadow" : "");
        for (k = 0; k < e->nsmp; k++) {
            if (e->smp[k].unit != unit) continue;
            if (!strcmp(e->smp[k].type, type)) break;
            same_unit++;
        }
        if (k == e->nsmp) {
            if (same_unit > 1 || e->nsmp == 64) {
                mx_fail(e, "texture unit with three sampler types",
                        "texture unit %d is used with more than two sampler types (%s)", unit, type);
                return "mx_none";
            }
            e->smp[k].unit = (uint8_t)unit;
            e->smp[k].shadow = (uint8_t)shadow;
            e->smp[k].binding = (uint16_t)(e->in->tex_base + (same_unit ? 240u : 0u) + (unsigned)unit);
            snprintf(e->smp[k].type, sizeof e->smp[k].type, "%s", type);
            e->nsmp++;
        }
        return mx_S(e, "mx_t%d_%s", unit, type);
    }
    return mx_S(e, "%ssampler%s%s(uvec2(c2[%uu], c2[%uu]))", pre, base, shadow ? "Shadow" : "", 8 + 2 * unit, 9 + 2 * unit);
}

static int tex_is_int(Mx *e, int unit, int shadow) {
    return !shadow && unit >= 0 && (e->in->int_tex >> unit & 1);
}

static const char *ARR(Mx *e, unsigned r) { return mx_S(e, "float(%s & 0xffffu)", mx_X(e, r)); }
static const char *FR(Mx *e, unsigned r)  { return mx_S(e, "F(%s)", mx_X(e, r)); }
static const char *IR(Mx *e, unsigned r)  { return mx_S(e, "int(%s)", mx_X(e, r)); }
static const char *const k_tex_base[8] = {"1D", "1DArray", "2D", "2DArray", "3D", NULL, "Cube", "CubeArray"};

/* coordinates of TEX / TLD4 / TMML-style instructions for texture type t (0..7), starting at register c */
static const char *tex_coords(Mx *e, unsigned t, unsigned c, int *dim) {
    switch (t) {
    case 0: *dim = 1; return FR(e, c);
    case 1: *dim = 2; return mx_S(e, "vec2(%s, %s)", FR(e, c + 1), ARR(e, c));
    case 2: *dim = 2; return mx_S(e, "vec2(%s, %s)", FR(e, c), FR(e, c + 1));
    case 3: *dim = 3; return mx_S(e, "vec3(%s, %s, %s)", FR(e, c + 1), FR(e, c + 2), ARR(e, c));
    case 4:
    case 6: *dim = 3; return mx_S(e, "vec3(%s, %s, %s)", FR(e, c), FR(e, c + 1), FR(e, c + 2));
    case 7: *dim = 4; return mx_S(e, "vec4(%s, %s, %s, %s)", FR(e, c + 1), FR(e, c + 2), FR(e, c + 3), ARR(e, c));
    }
    mx_fail(e, "texture type", "texture type %u (3D array)", t);
    *dim = 1;
    return "0.0";
}

/* shadow coordinate vector: GLSL wants the reference as the last component (except cube arrays) */
static const char *shadow_coords(Mx *e, unsigned t, const char *coords, int dim, const char *dref) {
    if (t == 7) return coords;                                   /* cube array: reference is a separate argument */
    if (t == 0) return mx_S(e, "vec3(%s, 0.0, %s)", coords, dref);
    return mx_S(e, "vec%d(%s, %s)", dim + 1, coords, dref);
}

static const char *tex_offset(Mx *e, unsigned t, const char *reg, int bits) {      /* signed 4-bit (TEX/TLD/TXD) or 6-bit (TLD4) fields */
    int step = bits == 4 ? 4 : 8;
    if (t == 6 || t == 7) {
        mx_fail(e, "texture offset", "offset on a cube texture");
        return "0";
    }
    if (t <= 1) return mx_S(e, "bitfieldExtract(int(%s), 0, %d)", reg, bits);
    if (t <= 3) return mx_S(e, "ivec2(bitfieldExtract(int(%s), 0, %d), bitfieldExtract(int(%s), %d, %d))", reg, bits, reg, step, bits);
    return mx_S(e, "ivec3(bitfieldExtract(int(%s), 0, %d), bitfieldExtract(int(%s), %d, %d), bitfieldExtract(int(%s), %d, %d))",
                reg, bits, reg, step, bits, reg, 2 * step, bits);
}

/* Vulkan GLSL wants texel offsets that are constant expressions; Maxwell's come from a register. Lowered for target 1:
 * an integer fetch adds the offset to its coordinates (exact); a filtered sample moves its coordinates by offset / size of
 * level lvl (exact at that level). shortcut: implicit-LOD samples use level 0 (wrong by a factor 2^lod on mip levels
 * above 0); fine for unmipped screen-space textures, upgrade with a textureQueryLod-based size if mipmapped ones show it. */
static const char *off_fetch(Mx *e, unsigned t, const char *coords, const char *off) {
    return t == 1 ? mx_S(e, "(%s + ivec2(%s, 0))", coords, off)
         : t == 3 ? mx_S(e, "(%s + ivec3(%s, 0))", coords, off)
         : mx_S(e, "(%s + %s)", coords, off);
}

static const char *off_shift(Mx *e, unsigned t, const char *smp, const char *coords, const char *off, const char *lvl) {
    switch (t) {
    case 0: return mx_S(e, "(%s + float(%s) / float(textureSize(%s, %s)))", coords, off, smp, lvl);
    case 1: return mx_S(e, "(%s + vec2(float(%s) / float(textureSize(%s, %s).x), 0.0))", coords, off, smp, lvl);
    case 2: return mx_S(e, "(%s + vec2(%s) / vec2(textureSize(%s, %s)))", coords, off, smp, lvl);
    case 3: return mx_S(e, "(%s + vec3(vec2(%s) / vec2(textureSize(%s, %s).xy), 0.0))", coords, off, smp, lvl);
    default: return mx_S(e, "(%s + vec3(%s) / vec3(textureSize(%s, %s)))", coords, off, smp, lvl);
    }
}

/* stores the components selected by mask into consecutive registers from rd */
static void tex_store_mask(Mx *e, unsigned mask, unsigned rd, int is_int) {
    unsigned r = rd;
    for (unsigned k = 0; k < 4; k++) {
        if (!(mask >> k & 1)) continue;
        if (r != 255) mx_emit(e, " %s = %s;", mx_D(e, r), is_int ? mx_S(e, "uint(tv[%u])", k) : mx_S(e, "U(tv[%u])", k));
        r = r == 255 ? 255 : r + 1;
    }
}

/* TEXS / TLDS / TLD4S: components into rd0, rd0+1, rd1, rd1+1, or packed as halves */
static void tex_store_pair(Mx *e, unsigned mask, unsigned rd0, unsigned rd1, int f16, int is_int) {
    unsigned idx = 0;
    const char *v[4] = {"0.0", "0.0", "0.0", "0.0"};
    for (unsigned k = 0; k < 4; k++) {
        if (!(mask >> k & 1)) continue;
        const char *val = is_int ? mx_S(e, "uint(tv[%u])", k) : mx_S(e, "U(tv[%u])", k);
        if (f16) {
            v[idx] = mx_S(e, "tv[%u]", k);
            idx++;
            continue;
        }
        unsigned r = idx == 0 ? rd0 : idx == 1 ? (rd0 == 255 ? 255 : rd0 + 1) : idx == 2 ? rd1 : (rd1 == 255 ? 255 : rd1 + 1);
        if (r != 255) mx_emit(e, " %s = %s;", mx_D(e, r), val);
        idx++;
    }
    if (f16) {
        if (idx >= 1 && rd0 != 255) mx_emit(e, " %s = packHalf2x16(vec2(%s, %s));", mx_D(e, rd0), v[0], idx >= 2 ? v[1] : "0.0");
        if (idx >= 3 && rd1 != 255) mx_emit(e, " %s = packHalf2x16(vec2(%s, %s));", mx_D(e, rd1), v[2], idx >= 4 ? v[3] : "0.0");
    }
}

static const char *tv_decl(int is_int, int sint) {
    return is_int ? (sint ? "ivec4 tv = " : "uvec4 tv = ") : "vec4 tv = ";
}

/* TEX (bound): coords at Ra, then [lod/bias] [offset] [dref] from Rb */
static void op_tex(Mx *e, uint64_t i) {
    unsigned t = MXB(i, 28, 3), mask = MXB(i, 31, 4), dc = MXB(i, 50, 1), aoffi = MXB(i, 54, 1), blod = MXB(i, 55, 3), meta = MXB(i, 20, 8);
    int unit = tex_unit(e, i), dim;
    if (unit < 0) return;
    if (MXB(i, 58, 1)) { mx_fail(e, "TEX.LC", "TEX with LOD clamp"); return; }
    if (blod == 4 || blod == 5 || !k_tex_base[t]) { mx_fail(e, "TEX", "TEX type %u lod mode %u", t, blod); return; }
    const char *coords = tex_coords(e, t, MXB(i, 8, 8), &dim), *lod = NULL, *off = NULL, *dref = NULL;
    if (blod >= 2) lod = FR(e, meta++);
    if (aoffi) off = tex_offset(e, t, mx_X(e, meta++), 4);
    if (dc) dref = FR(e, meta++);
    int explicit_lod = blod == 1 || blod == 3 || blod == 7, bias = blod == 2 || blod == 6, is_int = tex_is_int(e, unit, dc);
    if (e->in->stage != MX_FRAGMENT && !explicit_lod) { explicit_lod = 1; bias = 0; lod = NULL; }
    const char *lodv = blod == 1 || !lod ? "0.0" : lod, *smp = SMP(e, unit, k_tex_base[t], dc), *call;
    if (off && e->in->target == 1) {
        coords = off_shift(e, t, smp, coords, off, explicit_lod ? mx_S(e, "int(%s)", lodv) : "0");
        off = NULL;
    }
    if (dc) {
        const char *p = shadow_coords(e, t, coords, dim, dref);
        if (t == 7 && (explicit_lod || off || bias)) { mx_fail(e, "TEX", "shadow cube array with lod/offset/bias"); return; }
        if (t == 7) call = mx_S(e, "texture(%s, %s, %s)", smp, p, dref);
        else if (explicit_lod) call = off ? mx_S(e, "textureLodOffset(%s, %s, %s, %s)", smp, p, lodv, off) : mx_S(e, "textureLod(%s, %s, %s)", smp, p, lodv);
        else call = off ? mx_S(e, "textureOffset(%s, %s, %s%s%s)", smp, p, off, bias ? ", " : "", bias ? lod : "") : mx_S(e, "texture(%s, %s%s%s)", smp, p, bias ? ", " : "", bias ? lod : "");
        mx_emit(e, "float sv = %s; vec4 tv = vec4(sv, sv, sv, 1.0);", call);
    } else {
        if (explicit_lod) call = off ? mx_S(e, "textureLodOffset(%s, %s, %s, %s)", smp, coords, lodv, off) : mx_S(e, "textureLod(%s, %s, %s)", smp, coords, lodv);
        else call = off ? mx_S(e, "textureOffset(%s, %s, %s%s%s)", smp, coords, off, bias ? ", " : "", bias ? lod : "") : mx_S(e, "texture(%s, %s%s%s)", smp, coords, bias ? ", " : "", bias ? lod : "");
        mx_emit(e, "%s%s;", tv_decl(is_int, e->in->sint_tex >> unit & 1), call);
    }
    tex_store_mask(e, mask, MXB(i, 0, 8), is_int);
    if (MXB(i, 51, 3) != 7) mx_emit(e, " %s = true;", mx_PD(e, MXB(i, 51, 3)));     /* sparse residency: always resident */
}

/* TEXS: compact sample, 14 encodings (suyu texture_fetch_swizzled.cpp) */
static void op_texs(Mx *e, uint64_t i) {
    static const uint8_t rg[8] = {1, 2, 4, 8, 3, 9, 10, 12}, rgba[5] = {7, 11, 13, 14, 15};
    unsigned enc = MXB(i, 53, 4), a = MXB(i, 8, 8), b = MXB(i, 20, 8), rd0 = MXB(i, 0, 8), rd1 = MXB(i, 28, 8), sw = MXB(i, 50, 3);
    int unit = tex_unit(e, i), shadow = enc == 4 || enc == 5 || enc == 6 || enc == 9;
    if (unit < 0) return;
    unsigned mask = rd1 == 255 ? rg[sw] : (sw < 5 ? rgba[sw] : 0);
    if (!mask) { mx_fail(e, "TEXS", "TEXS swizzle %u", sw); return; }
    int vs = e->in->stage != MX_FRAGMENT, is_int = tex_is_int(e, unit, shadow);
    /* V1 the 2D sampler is named only by the encodings that use it. SMP() DECLARES the sampler in the Vulkan text;
     * asked for every encoding it left an unused "sampler2D" on the unit of a 3D / cube / array fetch (the real one then
     * sat at binding 240 + unit and the back end bound a dummy to the unused 2D one). */
    const char *call = NULL, *s2 = enc >= 1 && enc <= 6 ? SMP(e, unit, "2D", shadow) : NULL;
    switch (enc) {
    case 0: call = mx_S(e, "textureLod(%s, %s, 0.0)", SMP(e, unit, "1D", 0), FR(e, a)); break;
    case 1: call = vs ? mx_S(e, "textureLod(%s, vec2(%s, %s), 0.0)", s2, FR(e, a), FR(e, b)) : mx_S(e, "texture(%s, vec2(%s, %s))", s2, FR(e, a), FR(e, b)); break;
    case 2: call = mx_S(e, "textureLod(%s, vec2(%s, %s), 0.0)", s2, FR(e, a), FR(e, b)); break;
    case 3: call = mx_S(e, "textureLod(%s, vec2(%s, %s), %s)", s2, FR(e, a), FR(e, a + 1), FR(e, b)); break;
    case 4: call = vs ? mx_S(e, "textureLod(%s, vec3(%s, %s, %s), 0.0)", s2, FR(e, a), FR(e, a + 1), FR(e, b)) : mx_S(e, "texture(%s, vec3(%s, %s, %s))", s2, FR(e, a), FR(e, a + 1), FR(e, b)); break;
    case 5: call = mx_S(e, "textureLod(%s, vec3(%s, %s, %s), %s)", s2, FR(e, a), FR(e, a + 1), FR(e, b + 1), FR(e, b)); break;
    case 6: call = mx_S(e, "textureLod(%s, vec3(%s, %s, %s), 0.0)", s2, FR(e, a), FR(e, a + 1), FR(e, b)); break;
    case 7: call = vs ? mx_S(e, "textureLod(%s, vec3(%s, %s, %s), 0.0)", SMP(e, unit, "2DArray", 0), FR(e, a + 1), FR(e, b), ARR(e, a))
                      : mx_S(e, "texture(%s, vec3(%s, %s, %s))", SMP(e, unit, "2DArray", 0), FR(e, a + 1), FR(e, b), ARR(e, a)); break;
    case 8: call = mx_S(e, "textureLod(%s, vec3(%s, %s, %s), 0.0)", SMP(e, unit, "2DArray", 0), FR(e, a + 1), FR(e, b), ARR(e, a)); break;
    case 9: call = mx_S(e, "textureLod(%s, vec4(%s, %s, %s, %s), 0.0)", SMP(e, unit, "2DArray", 1), FR(e, a + 1), FR(e, b), ARR(e, a), FR(e, b + 1)); break;
    case 10: call = vs ? mx_S(e, "textureLod(%s, vec3(%s, %s, %s), 0.0)", SMP(e, unit, "3D", 0), FR(e, a), FR(e, a + 1), FR(e, b))
                       : mx_S(e, "texture(%s, vec3(%s, %s, %s))", SMP(e, unit, "3D", 0), FR(e, a), FR(e, a + 1), FR(e, b)); break;
    case 11: call = mx_S(e, "textureLod(%s, vec3(%s, %s, %s), 0.0)", SMP(e, unit, "3D", 0), FR(e, a), FR(e, a + 1), FR(e, b)); break;
    case 12: call = vs ? mx_S(e, "textureLod(%s, vec3(%s, %s, %s), 0.0)", SMP(e, unit, "Cube", 0), FR(e, a), FR(e, a + 1), FR(e, b))
                       : mx_S(e, "texture(%s, vec3(%s, %s, %s))", SMP(e, unit, "Cube", 0), FR(e, a), FR(e, a + 1), FR(e, b)); break;
    case 13: call = mx_S(e, "textureLod(%s, vec3(%s, %s, %s), %s)", SMP(e, unit, "Cube", 0), FR(e, a), FR(e, a + 1), FR(e, b), FR(e, b + 1)); break;
    default: mx_fail(e, "TEXS", "TEXS encoding %u", enc); return;
    }
    if (shadow) mx_emit(e, "float sv = %s; vec4 tv = vec4(sv, sv, sv, 1.0);", call);
    else mx_emit(e, "%s%s;", tv_decl(is_int, e->in->sint_tex >> unit & 1), call);
    tex_store_pair(e, mask, rd0, rd1, !MXB(i, 59, 1), is_int);
}

/* Track O (MxIn.screen_scale, fragment stage): the integer coordinates of a texelFetch from a 2D sampler are in the game's
 * texel grid; the image may be smaller (internal resolution scale). mx_tf maps them with the ratio real size / the size
 * the game was told (c2 words 96 + 4u, the table TXQ reads); it returns them unchanged when the two are equal. An offset
 * is added first (then *off is cleared). */
static const char *tf_scaled(Mx *e, int unit, const char *smp, const char *coords, const char **off) {
    if (!e->in->screen_scale || e->in->target != 1 || e->in->stage != MX_FRAGMENT) return coords;
    unsigned w = 96 + 4 * (unsigned)unit;
    e->uses_tf = 1;
    e->cbufs |= 4;
    if (off && *off) {
        coords = mx_S(e, "(%s + %s)", coords, *off);
        *off = NULL;
    }
    return mx_S(e, "mx_tf(%s, textureSize(%s, 0), c2[%uu], c2[%uu])", coords, smp, w, w + 1);
}

/* TLD (bound): integer coords, [lod] [offset] [sample] from Rb */
static void op_tld(Mx *e, uint64_t i) {
    unsigned t = MXB(i, 28, 3), mask = MXB(i, 31, 4), c = MXB(i, 8, 8), meta = MXB(i, 20, 8), ms = MXB(i, 50, 1);
    int unit = tex_unit(e, i);
    if (unit < 0) return;
    if (MXB(i, 54, 1)) { mx_fail(e, "TLD.CL", "TLD with LOD clamp"); return; }
    const char *coords, *base;
    switch (t) {
    case 0: coords = IR(e, c); base = "1D"; break;
    case 1: coords = mx_S(e, "ivec2(%s, int(%s & 0xffffu))", IR(e, c + 1), mx_X(e, c)); base = "1DArray"; break;
    case 2: coords = mx_S(e, "ivec2(%s, %s)", IR(e, c), IR(e, c + 1)); base = ms ? "2DMS" : "2D"; break;
    case 3: coords = mx_S(e, "ivec3(%s, %s, int(%s & 0xffffu))", IR(e, c + 1), IR(e, c + 2), mx_X(e, c)); base = ms ? "2DMSArray" : "2DArray"; break;
    case 4: coords = mx_S(e, "ivec3(%s, %s, %s)", IR(e, c), IR(e, c + 1), IR(e, c + 2)); base = "3D"; break;
    default: mx_fail(e, "TLD", "TLD texture type %u", t); return;
    }
    const char *lod = MXB(i, 55, 1) ? IR(e, meta++) : "0";
    const char *off = MXB(i, 35, 1) ? tex_offset(e, t, mx_X(e, meta++), 4) : NULL;
    const char *smpl = ms ? IR(e, meta++) : NULL;
    int is_int = tex_is_int(e, unit, 0);
    const char *smp = SMP(e, unit, base, 0), *call;
    if (t == 2 && !ms) coords = tf_scaled(e, unit, smp, coords, &off);
    if (off && e->in->target == 1) { coords = off_fetch(e, t, coords, off); off = NULL; }
    if (ms) call = mx_S(e, "texelFetch(%s, %s, %s)", smp, coords, smpl);
    else call = off ? mx_S(e, "texelFetchOffset(%s, %s, %s, %s)", smp, coords, lod, off) : mx_S(e, "texelFetch(%s, %s, %s)", smp, coords, lod);
    mx_emit(e, "%s%s;", tv_decl(is_int, e->in->sint_tex >> unit & 1), call);
    tex_store_mask(e, mask, MXB(i, 0, 8), is_int);
    if (MXB(i, 51, 3) != 7) mx_emit(e, " %s = true;", mx_PD(e, MXB(i, 51, 3)));
}

static void op_tlds(Mx *e, uint64_t i) {
    static const uint8_t rg[8] = {1, 2, 4, 8, 3, 9, 10, 12}, rgba[5] = {7, 11, 13, 14, 15};
    unsigned enc = MXB(i, 53, 4), a = MXB(i, 8, 8), b = MXB(i, 20, 8), rd0 = MXB(i, 0, 8), rd1 = MXB(i, 28, 8), sw = MXB(i, 50, 3);
    int unit = tex_unit(e, i);
    if (unit < 0) return;
    unsigned mask = rd1 == 255 ? rg[sw] : (sw < 5 ? rgba[sw] : 0);
    if (!mask) { mx_fail(e, "TLDS", "TLDS swizzle %u", sw); return; }
    int is_int = tex_is_int(e, unit, 0);
    const char *call, *off;
    switch (enc) {
    case 0: call = mx_S(e, "texelFetch(%s, %s, 0)", SMP(e, unit, "1D", 0), IR(e, a)); break;
    case 1: call = mx_S(e, "texelFetch(%s, %s, %s)", SMP(e, unit, "1D", 0), IR(e, a), IR(e, b)); break;
#define TLDS_RS (e->in->screen_scale && e->in->target == 1 && e->in->stage == MX_FRAGMENT)       /* see tf_scaled */
    case 2:
        if (TLDS_RS) { const char *sm = SMP(e, unit, "2D", 0); call = mx_S(e, "texelFetch(%s, %s, 0)", sm, tf_scaled(e, unit, sm, mx_S(e, "ivec2(%s, %s)", IR(e, a), IR(e, b)), NULL)); break; }
        call = mx_S(e, "texelFetch(%s, ivec2(%s, %s), 0)", SMP(e, unit, "2D", 0), IR(e, a), IR(e, b));
        break;
    case 4:
        off = tex_offset(e, 2, mx_X(e, b), 4);
        if (TLDS_RS) { const char *sm = SMP(e, unit, "2D", 0); call = mx_S(e, "texelFetch(%s, %s, 0)", sm, tf_scaled(e, unit, sm, mx_S(e, "ivec2(%s, %s)", IR(e, a), IR(e, a + 1)), &off)); break; }
        if (e->in->target == 1) { call = mx_S(e, "texelFetch(%s, ivec2(%s, %s) + %s, 0)", SMP(e, unit, "2D", 0), IR(e, a), IR(e, a + 1), off); break; }
        call = mx_S(e, "texelFetchOffset(%s, ivec2(%s, %s), 0, %s)", SMP(e, unit, "2D", 0), IR(e, a), IR(e, a + 1), off);
        break;
    case 5:
        if (TLDS_RS) { const char *sm = SMP(e, unit, "2D", 0); call = mx_S(e, "texelFetch(%s, %s, %s)", sm, tf_scaled(e, unit, sm, mx_S(e, "ivec2(%s, %s)", IR(e, a), IR(e, a + 1)), NULL), IR(e, b)); break; }
        call = mx_S(e, "texelFetch(%s, ivec2(%s, %s), %s)", SMP(e, unit, "2D", 0), IR(e, a), IR(e, a + 1), IR(e, b));
        break;
    case 6: call = mx_S(e, "texelFetch(%s, ivec2(%s, %s), %s)", SMP(e, unit, "2DMS", 0), IR(e, a), IR(e, a + 1), IR(e, b)); break;
    case 7: call = mx_S(e, "texelFetch(%s, ivec3(%s, %s, %s), 0)", SMP(e, unit, "3D", 0), IR(e, a), IR(e, a + 1), IR(e, b)); break;
    case 8: call = mx_S(e, "texelFetch(%s, ivec3(%s, %s, int(%s & 0xffffu)), 0)", SMP(e, unit, "2DArray", 0), IR(e, b), IR(e, b + 1), mx_X(e, a)); break;
    case 12:
        off = tex_offset(e, 2, mx_X(e, b + 1), 4);
        if (TLDS_RS) { const char *sm = SMP(e, unit, "2D", 0); call = mx_S(e, "texelFetch(%s, %s, %s)", sm, tf_scaled(e, unit, sm, mx_S(e, "ivec2(%s, %s)", IR(e, a), IR(e, a + 1)), &off), IR(e, b)); break; }
        if (e->in->target == 1) { call = mx_S(e, "texelFetch(%s, ivec2(%s, %s) + %s, %s)", SMP(e, unit, "2D", 0), IR(e, a), IR(e, a + 1), off, IR(e, b)); break; }
        call = mx_S(e, "texelFetchOffset(%s, ivec2(%s, %s), %s, %s)", SMP(e, unit, "2D", 0), IR(e, a), IR(e, a + 1), IR(e, b), off);
        break;
    default: mx_fail(e, "TLDS", "TLDS encoding %u", enc); return;
    }
    mx_emit(e, "%s%s;", tv_decl(is_int, e->in->sint_tex >> unit & 1), call);
    tex_store_pair(e, mask, rd0, rd1, !MXB(i, 59, 1), is_int);
}

/* TLD4 (bound): gather */
static void op_tld4(Mx *e, uint64_t i) {
    unsigned t = MXB(i, 28, 3), mask = MXB(i, 31, 4), dc = MXB(i, 50, 1), meta = MXB(i, 20, 8), comp = MXB(i, 56, 2), ot = MXB(i, 54, 2);
    int unit = tex_unit(e, i), dim;
    if (unit < 0) return;
    if (t != 2 && t != 3 && t != 6 && t != 7) { mx_fail(e, "TLD4", "gather on texture type %u", t); return; }
    if (ot == 3 || (ot == 2 && t != 2 && t != 3)) { mx_fail(e, "TLD4.PTP", "gather offset mode %u on texture type %u", ot, t); return; }
    const char *coords = tex_coords(e, t, MXB(i, 8, 8), &dim), *off = ot == 1 ? tex_offset(e, t, mx_X(e, meta++), 6) : NULL, *call;
    const char *p1 = ot == 2 ? mx_X(e, meta++) : NULL, *p2 = ot == 2 ? mx_X(e, meta++) : NULL, *dref = dc ? FR(e, meta++) : NULL;
    int is_int = tex_is_int(e, unit, dc);
    const char *smp = SMP(e, unit, k_tex_base[t], dc);
    if (ot == 2) {
        /* four independent texel offsets (x, y pairs of signed 6-bit fields at bits 0, 8, 16, 24 of two registers). GLSL's
         * textureGatherOffsets wants constants, so each texel is taken as the (i0, j0) texel (.w) of an offset gather. */
        static const char *const o[4] = {"o1.xy", "o1.zw", "o2.xy", "o2.zw"};
        mx_emit(e, "ivec4 o1 = ivec4(bitfieldExtract(int(%s), 0, 6), bitfieldExtract(int(%s), 8, 6), bitfieldExtract(int(%s), 16, 6), bitfieldExtract(int(%s), 24, 6));", p1, p1, p1, p1);
        mx_emit(e, " ivec4 o2 = ivec4(bitfieldExtract(int(%s), 0, 6), bitfieldExtract(int(%s), 8, 6), bitfieldExtract(int(%s), 16, 6), bitfieldExtract(int(%s), 24, 6));", p2, p2, p2, p2);
        mx_emit(e, " %s tv;", dc ? "vec4" : is_int ? ((e->in->sint_tex >> unit & 1) ? "ivec4" : "uvec4") : "vec4");
        for (int k = 0; k < 4; k++) {
            if (dc) mx_emit(e, " tv[%d] = textureGatherOffset(%s, %s, %s, %s).w;", k, smp, coords, dref, o[k]);
            else mx_emit(e, " tv[%d] = textureGatherOffset(%s, %s, %s, %u).w;", k, smp, coords, o[k], comp);
        }
        tex_store_mask(e, mask, MXB(i, 0, 8), is_int);
        if (MXB(i, 51, 3) != 7) mx_emit(e, " %s = true;", mx_PD(e, MXB(i, 51, 3)));
        return;
    }
    if (dc) call = off ? mx_S(e, "textureGatherOffset(%s, %s, %s, %s)", smp, coords, dref, off) : mx_S(e, "textureGather(%s, %s, %s)", smp, coords, dref);
    else call = off ? mx_S(e, "textureGatherOffset(%s, %s, %s, %u)", smp, coords, off, comp) : mx_S(e, "textureGather(%s, %s, %u)", smp, coords, comp);
    mx_emit(e, "%s%s;", dc ? "vec4 tv = " : tv_decl(is_int, e->in->sint_tex >> unit & 1), call);
    tex_store_mask(e, mask, MXB(i, 0, 8), is_int);
    if (MXB(i, 51, 3) != 7) mx_emit(e, " %s = true;", mx_PD(e, MXB(i, 51, 3)));
}

static void op_tld4s(Mx *e, uint64_t i) {
    unsigned a = MXB(i, 8, 8), b = MXB(i, 20, 8), comp = MXB(i, 52, 2), dc = MXB(i, 50, 1), aoffi = MXB(i, 51, 1);
    int unit = tex_unit(e, i);
    if (unit < 0) return;
    int is_int = tex_is_int(e, unit, dc);
    const char *smp = SMP(e, unit, "2D", dc), *call;
    if (aoffi) {
        const char *off = tex_offset(e, 2, mx_X(e, b), 6), *co = mx_S(e, "vec2(%s, %s)", FR(e, a), FR(e, a + 1));
        call = dc ? mx_S(e, "textureGatherOffset(%s, %s, %s, %s)", smp, co, FR(e, b + 1), off) : mx_S(e, "textureGatherOffset(%s, %s, %s, %u)", smp, co, off, comp);
    } else if (dc) {
        call = mx_S(e, "textureGather(%s, vec2(%s, %s), %s)", smp, FR(e, a), FR(e, a + 1), FR(e, b));
    } else {
        call = mx_S(e, "textureGather(%s, vec2(%s, %s), %u)", smp, FR(e, a), FR(e, b), comp);
    }
    mx_emit(e, "%s%s;", dc ? "vec4 tv = " : tv_decl(is_int, e->in->sint_tex >> unit & 1), call);
    tex_store_pair(e, 15, MXB(i, 0, 8), MXB(i, 28, 8), MXB(i, 55, 1), is_int);    /* precision bit: 1 = F16 here */
}

static void op_tmml(Mx *e, uint64_t i) {
    unsigned t = MXB(i, 28, 3), c = MXB(i, 8, 8), mask = MXB(i, 31, 4), r = MXB(i, 0, 8);
    int unit = tex_unit(e, i);
    if (unit < 0) return;
    if (e->in->stage != MX_FRAGMENT) { mx_fail(e, "TMML", "LOD query outside a fragment shader"); return; }
    const char *coords;
    switch (t) {
    case 0: coords = FR(e, c); break;
    case 1: coords = FR(e, c + 1); break;
    case 2: coords = mx_S(e, "vec2(%s, %s)", FR(e, c), FR(e, c + 1)); break;
    case 3: coords = mx_S(e, "vec2(%s, %s)", FR(e, c + 1), FR(e, c + 2)); break;
    case 4:
    case 6: coords = mx_S(e, "vec3(%s, %s, %s)", FR(e, c), FR(e, c + 1), FR(e, c + 2)); break;
    case 7: coords = mx_S(e, "vec3(%s, %s, %s)", FR(e, c + 1), FR(e, c + 2), FR(e, c + 3)); break;
    default: mx_fail(e, "TMML", "type %u", t); return;
    }
    mx_emit(e, "vec2 q = textureQueryLod(%s, %s);", SMP(e, unit, k_tex_base[t], 0), coords);
    for (unsigned k = 0; k < 4; k++) {
        if (!(mask >> k & 1)) continue;
        if (r != 255) mx_emit(e, " %s = %s;", mx_D(e, r), k < 2 ? mx_S(e, "uint(int(q[%u] * 256.0))", k) : "0u");      /* fixed point 8.8 */
        r = r == 255 ? 255 : r + 1;
    }
}

static void op_txd(Mx *e, uint64_t i) {
    unsigned t = MXB(i, 28, 3), mask = MXB(i, 31, 4), c = MXB(i, 8, 8), d = MXB(i, 20, 8);
    int unit = tex_unit(e, i);
    if (unit < 0) return;
    if (MXB(i, 50, 1)) { mx_fail(e, "TXD.LC", "TXD with LOD clamp"); return; }
    const char *coords, *dx, *dy;
    unsigned last;
    switch (t) {
    case 0: coords = FR(e, c); last = c + 1; dx = FR(e, d); dy = FR(e, d + 1); break;
    case 1: coords = mx_S(e, "vec2(%s, %s)", FR(e, c), ARR(e, c + 1)); last = c + 1; dx = FR(e, d); dy = FR(e, d + 1); break;
    case 2:
        coords = mx_S(e, "vec2(%s, %s)", FR(e, c), FR(e, c + 1));
        last = c + 2;
        dx = mx_S(e, "vec2(%s, %s)", FR(e, d), FR(e, d + 2));
        dy = mx_S(e, "vec2(%s, %s)", FR(e, d + 1), FR(e, d + 3));
        break;
    case 3:
        coords = mx_S(e, "vec3(%s, %s, %s)", FR(e, c), FR(e, c + 1), ARR(e, c + 2));
        last = c + 2;
        dx = mx_S(e, "vec2(%s, %s)", FR(e, d), FR(e, d + 2));
        dy = mx_S(e, "vec2(%s, %s)", FR(e, d + 1), FR(e, d + 3));
        break;
    default: mx_fail(e, "TXD", "TXD texture type %u", t); return;
    }
    const char *off = NULL;
    if (MXB(i, 35, 1)) {
        const char *rl = mx_X(e, last);
        off = t <= 1 ? mx_S(e, "bitfieldExtract(int(%s), 16, 4)", rl) : mx_S(e, "ivec2(bitfieldExtract(int(%s), 16, 4), bitfieldExtract(int(%s), 20, 4))", rl, rl);
    }
    int is_int = tex_is_int(e, unit, 0);
    const char *smp = SMP(e, unit, k_tex_base[t], 0);
    if (off && e->in->target == 1) { coords = off_shift(e, t, smp, coords, off, "0"); off = NULL; }
    mx_emit(e, "%s%s;", tv_decl(is_int, e->in->sint_tex >> unit & 1),
            off ? mx_S(e, "textureGradOffset(%s, %s, %s, %s, %s)", smp, coords, dx, dy, off) : mx_S(e, "textureGrad(%s, %s, %s, %s)", smp, coords, dx, dy));
    tex_store_mask(e, mask, MXB(i, 0, 8), is_int);
    if (MXB(i, 51, 3) != 7) mx_emit(e, " %s = true;", mx_PD(e, MXB(i, 51, 3)));
}

/* TXQ (bound): dimensions from the table nvn_gl.c keeps in c2 (words 96 + 4u: width, height, depth/layers, levels | is3d << 16) */
static void op_txq(Mx *e, uint64_t i) {
    unsigned mode = MXB(i, 22, 3), mask = MXB(i, 31, 4), r = MXB(i, 0, 8);
    int unit = tex_unit(e, i);
    if (unit < 0) return;
    if (mode != 1) { mx_fail(e, "TXQ", "TXQ mode %u", mode); return; }
    unsigned w = 96 + 4 * (unsigned)unit;
    mx_emit(e, "uint lq = %s; uint lv = c2[%uu]; uvec4 tq = uvec4(c2[%uu] == 0u ? 0u : max(c2[%uu] >> lq, 1u), c2[%uu] == 0u ? 0u : max(c2[%uu] >> lq, 1u),"
               " (lv >> 16) != 0u ? max(c2[%uu] >> lq, 1u) : c2[%uu], lv & 0xffffu);", A8, w + 3, w, w, w + 1, w + 1, w + 2, w + 2);
    for (unsigned k = 0; k < 4; k++) {
        if (!(mask >> k & 1)) continue;
        if (r != 255) mx_emit(e, " %s = tq[%u];", mx_D(e, r), k);
        r = r == 255 ? 255 : r + 1;
    }
}

int mx_emit_tex(Mx *e, int op, uint64_t i) {
    switch (op) {
    case MXOP_TEX:   op_tex(e, i); break;
    case MXOP_TEXS:  op_texs(e, i); break;
    case MXOP_TLD:   op_tld(e, i); break;
    case MXOP_TLDS:  op_tlds(e, i); break;
    case MXOP_TLD4:  op_tld4(e, i); break;
    case MXOP_TLD4S: op_tld4s(e, i); break;
    case MXOP_TMML:  op_tmml(e, i); break;
    case MXOP_TXD:   op_txd(e, i); break;
    case MXOP_TXQ:   op_txq(e, i); break;
    default: return 0;
    }
    return 1;
}
