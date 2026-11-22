/*
 * CerezaPC NVN OpenGL Backend — Tegra Block-Linear Texture Layout
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- Tegra block-linear layout
 * Rules, storage sizes and de-swizzling come from tex_decode.c (tex_layout / tex_deswizzle_level), which was
 * checked against the game's packaged textures; in particular 3D textures use block height 1 and a block depth. */
static void tex_lay(const TexBuilder *b, TexLayout *L) {
    tex_layout(L, b->target, b->format, b->width, b->height, b->depth, b->levels, b->flags & ~0x50, 0, b->has_layout && b->layout[0] <= 4 ? b->layout[0] : -1, b->has_layout ? b->layout[1] : 0);
}
static int tex_layers(const TexBuilder *b) {
    switch (b->target) {
    case 3: case 4: case 6: case 9: return b->depth > 0 ? b->depth : 1;     /* arrays; a cube array counts faces */
    case 8: return 6;
    }
    return 1;
}
static int lvl(int v, int l) { v >>= l; return v > 0 ? v : 1; }
/* Size of the whole texture in pool memory (reserved) and of the part that holds texels (for bounds checks). */
static size_t tex_storage_size2(const TexBuilder *b, size_t *data_size) {
    Fmt f;
    TexLayout L;
    size_t s;
    if (!fmt_get(b->format, &f)) { if (data_size) *data_size = 0x1000; return 0x1000; }
    if (b->flags & 0x10) {
        s = (size_t)(b->stride ? b->stride : (int64_t)b->width * f.bpb) * (size_t)(b->height > 0 ? b->height : 1);
        if (data_size) *data_size = s;
        return s;
    }
    tex_lay(b, &L);
    s = L.size;
    if (data_size) *data_size = L.data_size;
    if (b->samples > 1) { s *= (size_t)b->samples; if (data_size) *data_size *= (size_t)b->samples; }
    return s;
}
static size_t tex_storage_size(const TexBuilder *b) { return tex_storage_size2(b, NULL); }

/* ---------------------------------------------------------------- textures on the render thread */
static uint32_t g_serial = 1;              /* one per submitted batch: texture memory is re-checked once per batch */
static GLuint g_fbo_read, g_dummy_tex;
static uint64_t g_dummy_handle;
static void fbo_purge(GLuint tex);

static GLenum gl_target(int t, int samples) {
    static const GLenum m[11] = {GL_TEXTURE_1D, GL_TEXTURE_2D, GL_TEXTURE_3D_, GL_TEXTURE_1D_ARRAY_, GL_TEXTURE_2D_ARRAY_, GL_TEXTURE_2D_MULTISAMPLE_,
                                 GL_TEXTURE_2D_MULTISAMPLE_ARRAY_, GL_TEXTURE_RECTANGLE_, GL_TEXTURE_CUBE_MAP_, GL_TEXTURE_CUBE_MAP_ARRAY_, GL_TEXTURE_BUFFER_};
    if (samples > 1 && t == 1) return GL_TEXTURE_2D_MULTISAMPLE_;
    if (samples > 1 && t == 4) return GL_TEXTURE_2D_MULTISAMPLE_ARRAY_;
    return t >= 0 && t < 11 ? m[t] : GL_TEXTURE_2D;
}
static void set_swizzle(GLenum tg, const uint8_t *swz) {
    static const GLint m[6] = {GL_ZERO, GL_ONE, GL_RED, GL_GREEN, GL_BLUE, GL_ALPHA};
    GLint v[4];
    if (swz[0] == 2 && swz[1] == 3 && swz[2] == 4 && swz[3] == 5) return;
    for (int i = 0; i < 4; i++) v[i] = m[swz[i] < 6 ? swz[i] : 0];
    glTexParameteriv(tg, GL_TEXTURE_SWIZZLE_RGBA_, v);
}

static void tex_realize(Tex *t) {
    static int nlog, nbad;
    Fmt f;
    TexBuilder *b = &t->b;
    if (!fmt_get(b->format, &f)) {
        g_st.unknown_fmt++;
        logf_limited(&nbad, 20, "nvn_gl: texture format 0x%x is not mapped; using RGBA8\n", b->format);
        fmt_get(0x25, &f);
    }
    { const TexFormat *tf = tex_format(b->format); if (tf && tf->sw_decode && tf->gl_sw_internal) f.internal = tf->gl_sw_internal; }
    GLenum tg = gl_target(b->target, b->samples);
    int w = b->width > 0 ? b->width : 1, h = b->height > 0 ? b->height : 1, d = b->depth > 0 ? b->depth : 1, levels = b->levels > 0 ? b->levels : 1, maxdim = w > h ? w : h, maxl = 1;
    if (b->target == 2 && d > maxdim) maxdim = d;
    while ((maxdim >> maxl) > 0) maxl++;
    if (levels > maxl) levels = maxl;
    t->glevels = levels;
    while (glGetError()) {}
    glGenTextures(1, &t->o.gl);
    glBindTexture(tg, t->o.gl);
    switch (tg) {
    case GL_TEXTURE_1D: glTexStorage1D(tg, levels, f.internal, w); break;
    case GL_TEXTURE_2D: case GL_TEXTURE_RECTANGLE_: case GL_TEXTURE_CUBE_MAP_: case GL_TEXTURE_1D_ARRAY_:
        glTexStorage2D(tg, levels, f.internal, w, tg == GL_TEXTURE_1D_ARRAY_ ? d : h); break;
    case GL_TEXTURE_3D_: case GL_TEXTURE_2D_ARRAY_: case GL_TEXTURE_CUBE_MAP_ARRAY_: glTexStorage3D(tg, levels, f.internal, w, h, d); break;
    case GL_TEXTURE_2D_MULTISAMPLE_: glTexStorage2DMultisample(tg, b->samples, f.internal, w, h, GL_TRUE); t->glevels = 1; break;
    case GL_TEXTURE_2D_MULTISAMPLE_ARRAY_: glTexStorage3DMultisample(tg, b->samples, f.internal, w, h, d, GL_TRUE); t->glevels = 1; break;
    default: glTexStorage2D(GL_TEXTURE_2D, levels, f.internal, w, h); break;
    }
    if (tg != GL_TEXTURE_2D_MULTISAMPLE_ && tg != GL_TEXTURE_2D_MULTISAMPLE_ARRAY_) {
        glTexParameteri(tg, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST);
        glTexParameteri(tg, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        set_swizzle(tg, b->swz);
        if (b->dsmode == 1) glTexParameteri(tg, GL_DEPTH_STENCIL_TEXTURE_MODE_, GL_STENCIL_INDEX_);
    }
    GLenum e = glGetError();
    g_st.tex_created++;
    if (b->format >= 0x01 && b->format <= 0x0c && !(b->flags & 0x10)) {       /* candidates for a glyph cache: block-linear single-channel textures */
        static int n1;
        logf_limited(&n1, 12, "nvn_gl: single-channel texture %dx%dx%d format 0x%x levels %d flags 0x%x swizzle %d%d%d%d -> gl %u\n", b->width, b->height, b->depth, b->format, b->levels, b->flags,
                     b->swz[0], b->swz[1], b->swz[2], b->swz[3], t->o.gl);
    }
    if (e || g_debug) logf_limited(&nlog, 80, "nvn_gl: texture target %d format 0x%x %dx%dx%d levels %d samples %d flags 0x%x -> gl %u%s (error 0x%x)\n", b->target, b->format,
                                   b->width, b->height, b->depth, b->levels, b->samples, b->flags, t->o.gl, e ? " FAILED" : "", e);
}

/* One level (one layer / face, or all slices of a 3D level) of tightly packed texels into the GL texture. */
static void tex_put(Tex *t, const Fmt *f, int level, int layer, int x, int y, int z, int w, int h, int d, const void *data) {
    GLenum tg = gl_target(t->b.target, t->b.samples);
    GLsizei size = (GLsizei)(((size_t)(w + f->bw - 1) / f->bw) * ((size_t)(h + f->bh - 1) / f->bh) * f->bpb * (size_t)d);
    glBindTexture(tg, t->o.gl);
    switch (tg) {
    case GL_TEXTURE_1D: glTexSubImage1D(tg, level, x, w, f->format, f->type, data); break;
    case GL_TEXTURE_CUBE_MAP_: tg = GL_TEXTURE_CUBE_MAP_POSITIVE_X_ + (GLenum)(layer % 6);    /* fall through */
    case GL_TEXTURE_2D: case GL_TEXTURE_RECTANGLE_: case GL_TEXTURE_1D_ARRAY_:
        if (f->kind == 4) glCompressedTexSubImage2D(tg, level, x, y, w, h, f->internal, size, data);
        else glTexSubImage2D(tg, level, x, y, w, h, f->format, f->type, data);
        break;
    case GL_TEXTURE_3D_: case GL_TEXTURE_2D_ARRAY_: case GL_TEXTURE_CUBE_MAP_ARRAY_:
        if (tg != GL_TEXTURE_3D_) z = layer;
        if (f->kind == 4) glCompressedTexSubImage3D(tg, level, x, y, z, w, h, d, f->internal, size, data);
        else glTexSubImage3D(tg, level, x, y, z, w, h, d, f->format, f->type, data);
        break;
    }
}

static uint64_t mem_hash(const uint8_t *p, size_t n, int full) {
    uint64_t h = 0x9E3779B97F4A7C15ULL ^ n, w;
    size_t words = n / 8, step = full || words <= 8192 ? 1 : words / 4096;
    for (size_t i = 0; i < words; i += step) { memcpy(&w, p + i * 8, 8); h = (h ^ w) * 0x100000001B3ULL; h ^= h >> 29; }
    return h;
}

