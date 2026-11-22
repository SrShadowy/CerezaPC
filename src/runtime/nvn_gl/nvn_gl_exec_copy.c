/*
 * CerezaPC NVN OpenGL Backend — Copy, Downsample & Clear Execution
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 350 lines.
 */

static int exec_copy_clear(const Cmd *m, const uint64_t *a, const void *blob) {
    switch (m->op) {
    case OP_COPY_BUF_TEX: {                    /* a0 buffer address, a1 texture, a4 flags, a5 / a6 row / image stride of its command buffer; blob: view, region */
        /* PR #14 (xtlg511): replay with the strides recorded in the command (a5/a6), not the running S.row_stride/S.image_stride */
        Tex *t = P(a[1]);
        View v;
        Fmt f;
        int r[6];
        if (!t || t->dead || !a[0]) break;
        memcpy(&v, blob, sizeof v);
        copy_region(blob + 24, r);
        if (!t->o.gl) tex_realize(t);
        if (!fmt_get(t->b.format, &f)) break;
        int level = (v.set & 0x81) == 0x81 ? v.lvl0 : 0, layer = (v.set & 0x82) == 0x82 ? v.lay0 : 0;
        {   /* one line per distinct destination (format, size): shows what is updated this way (movie frames, glyph caches, ...) */
            static struct { int fmt, w, h; } seen[32];
            static int nseen;
            int k;
            for (k = 0; k < nseen && !(seen[k].fmt == t->b.format && seen[k].w == t->b.width && seen[k].h == t->b.height); k++) {}
            if (k == nseen && nseen < 32) {
                size_t nz = 0, bytes = (size_t)r[3] * (size_t)r[4] * f.bpb / (size_t)(f.bw * f.bh);
                for (size_t q = 0; q < bytes; q++) nz += ((const uint8_t *)P(a[0]))[q] != 0;
                seen[nseen].fmt = t->b.format; seen[nseen].w = t->b.width; seen[nseen++].h = t->b.height;
                printf("nvn_gl: CopyBufferToTexture into %dx%dx%d format 0x%x target %d levels %d flags 0x%x swizzle %d%d%d%d: region %d,%d,%d %dx%dx%d level %d layer %d, row stride %lld, %zu of %zu source bytes non-zero\n",
                       t->b.width, t->b.height, t->b.depth, t->b.format, t->b.target, t->b.levels, t->b.flags, t->b.swz[0], t->b.swz[1], t->b.swz[2], t->b.swz[3],
                       r[0], r[1], r[2], r[3], r[4], r[5], level, layer, (long long)a[5], nz, bytes);     /* PR #14 (xtlg511): the command's own row stride */
            }
        }
        /* PR #14 (xtlg511): the strides of the command buffer that recorded this copy (a5 / a6), not the running S state */
        if (a[5] && f.kind != 4) glPixelStorei(GL_UNPACK_ROW_LENGTH_, (GLint)((int64_t)a[5] / f.bpb));      /* nvnCommandBufferSetCopyRowStride */
        if (a[6] && a[5] && f.kind != 4) glPixelStorei(0x806E /* UNPACK_IMAGE_HEIGHT */, (GLint)((int64_t)a[6] / (int64_t)a[5]));   /* SetCopyImageStride */
        if (t->b.target != 2 && t->b.target != 4 && t->b.target != 9 && t->b.target != 8) layer = 0;
        else if (t->b.target != 2) layer += r[2];
        tex_put(t, &f, level, layer, r[0], r[1], r[2], r[3], r[4], r[5] > 0 ? r[5] : 1, P(a[0]));
        glPixelStorei(GL_UNPACK_ROW_LENGTH_, 0); glPixelStorei(0x806E, 0);
        t->gpu_written = 1; t->uploaded = 1;
        g_st.copies++;
        break;
    }
    case OP_COPY_TEX_TEX: {                    /* a0 src, a3 dst, a6 flags; blob: src view, src region, dst view, dst region */
        Tex *s = P(a[0]), *d = P(a[3]);
        View sv, dv;
        int sr[6], dr[6];
        if (!s || !d || s->dead || d->dead) break;
        memcpy(&sv, blob, sizeof sv); copy_region(blob + 24, sr);
        memcpy(&dv, blob + 48, sizeof dv); copy_region(blob + 72, dr);
        if (a[6] & 4) { dr[0] += dr[3]; dr[3] = -dr[3]; }      /* NVN_COPY_FLAGS_MIRROR_X / MIRROR_Y */
        if (a[6] & 8) { dr[1] += dr[4]; dr[4] = -dr[4]; }
        { LONG64 pf0 = pf_now(); blit_tex(s, &sv, sr, d, &dv, dr, (int)(a[6] & 1)); pf_add(PF_COPY, pf0); }
        break;
    }
    case OP_DOWNSAMPLE: {
        Tex *s = P(a[0]), *d = P(a[1]);
        if (!s || !d || s->dead || d->dead) break;
        int sr[6] = {0, 0, 0, s->b.width, s->b.height, 1}, dr[6] = {0, 0, 0, d->b.width, d->b.height, 1};
        blit_tex(s, NULL, sr, d, NULL, dr, 0);
        break;
    }
    case OP_COPY_TEX_BUF: {                    /* a0 texture, a3 buffer address, a5 / a6 row / image stride of its command buffer; blob: view, region */
        Tex *t = P(a[0]);
        View v;
        Fmt f;
        int r[6];
        if (!t || t->dead || !a[3] || !t->o.gl || !fmt_get(t->b.format, &f)) break;
        memcpy(&v, blob, sizeof v);
        copy_region(blob + 24, r);
        int level = (v.set & 0x81) == 0x81 ? v.lvl0 : 0, layer = (v.set & 0x82) == 0x82 ? v.lay0 : 0, d = r[5] > 0 ? r[5] : 1;
        int z = t->b.target == 2 ? r[2] : layer + r[2];
        size_t bytes = ((size_t)(r[3] + f.bw - 1) / f.bw) * ((size_t)(r[4] + f.bh - 1) / f.bh) * f.bpb * (size_t)d;
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        compute_flush();
        /* PR #14 (xtlg511): the strides of the command buffer that recorded this copy (a5 / a6), not the running S state */
        if (a[5] && f.kind != 4) { glPixelStorei(0x0D02 /* PACK_ROW_LENGTH */, (GLint)((int64_t)a[5] / f.bpb)); bytes = (size_t)a[5] * (size_t)r[4] * (size_t)d; }
        if (a[6] && a[5] && f.kind != 4) { glPixelStorei(0x806C /* PACK_IMAGE_HEIGHT */, (GLint)((int64_t)a[6] / (int64_t)a[5])); bytes = (size_t)a[6] * (size_t)d; }
        if (f.kind == 4) glGetCompressedTextureSubImage(t->o.gl, level, r[0], r[1], z, r[3], r[4], d, (GLsizei)bytes, P(a[3]));
        else glGetTextureSubImage(t->o.gl, level, r[0], r[1], z, r[3], r[4], d, f.format, f.type, (GLsizei)bytes, P(a[3]));
        glPixelStorei(0x0D02, 0); glPixelStorei(0x806C, 0);
        g_arena_gen++;
        g_st.copies++;
        break;
    }
    case OP_COPY_BUF_BUF: if (a[0] && a[1]) memmove(P(a[1]), P(a[0]), (size_t)a[2]); g_arena_gen++; break;
    case OP_UPDATE_UBO: if (a[0]) memcpy((uint8_t *)P(a[0]) + a[2], blob, (size_t)a[3]); g_arena_gen++; break;
    case OP_CLEAR_BUF: if (a[0]) { uint32_t v = (uint32_t)a[2]; for (uint64_t i = 0; i + 4 <= a[1]; i += 4) memcpy((uint8_t *)P(a[0]) + i, &v, 4); } g_arena_gen++; break;
    case OP_ROWSTRIDE: S.row_stride = (int64_t)a[0]; break;      /* PR #14 (xtlg511): no longer read by the copies (they carry their own strides); kept as state */
    case OP_IMAGESTRIDE: S.image_stride = (int64_t)a[0]; break;
    case OP_DEPTHBOUNDS: {                     /* depth bounds test: fragments pass when the depth already in the buffer is inside [near, far] */
        float v[2];
        memcpy(v, &a[1], 8);
        if (!gl_has(glDepthBoundsEXT, "glDepthBoundsEXT")) break;
        if (a[0] & 1) { glEnable(0x8890 /* DEPTH_BOUNDS_TEST_EXT */); glDepthBoundsEXT(v[0], v[1]); } else glDisable(0x8890);
        break;
    }
    case OP_CONSRASTER: if (a[0] & 1) glEnable(0x9346 /* CONSERVATIVE_RASTERIZATION_NV */); else glDisable(0x9346); break;
    case OP_CONSDILATE: { float v; memcpy(&v, &a[0], 4); if (gl_has(glConservativeRasterParameterfNV, "glConservativeRasterParameterfNV")) glConservativeRasterParameterfNV(0x9379 /* CONSERVATIVE_RASTER_DILATE_NV */, v); break; }
    case OP_SUBPIXEL: if (gl_has(glSubpixelPrecisionBiasNV, "glSubpixelPrecisionBiasNV")) glSubpixelPrecisionBiasNV((GLuint)a[0], (GLuint)a[1]); break;
    case OP_VPSWIZZLE:
        if (!gl_has(glViewportSwizzleNV, "glViewportSwizzleNV")) break;
        for (int i = 0; i < (int)a[1] && (int)a[0] + i < 16; i++) { int v[4]; memcpy(v, blob + i * 16, 16); glViewportSwizzleNV((GLuint)a[0] + (GLuint)i, 0x9350 + (GLenum)(v[0] & 7), 0x9350 + (GLenum)(v[1] & 7), 0x9350 + (GLenum)(v[2] & 7), 0x9350 + (GLenum)(v[3] & 7)); }
        break;
    case OP_TESSLEVELS: if (gl_has(glPatchParameterfv, "glPatchParameterfv")) glPatchParameterfv(a[0] ? 0x8E74 /* PATCH_DEFAULT_OUTER_LEVEL */ : 0x8E73, (const GLfloat *)blob); break;
    case OP_BARRIER:                           /* NVNbarrierBits: 2 / 4 order fragments (rendering to a texture that is being sampled), 8 indirect data, 0x10 texture memory changed */
        if ((a[0] & 6) && gl_has(glTextureBarrier, "glTextureBarrier")) glTextureBarrier();
        if (a[0] & 8) compute_flush();
        if (a[0] & 0x10) g_serial++;
        break;
    case OP_DISCARD: {                         /* the contents of an attachment are no longer needed */
        GLenum att[2] = {GL_DEPTH_ATTACHMENT_, GL_STENCIL_ATTACHMENT_};
        if (!S.have_fbo || !gl_has(glInvalidateFramebuffer, "glInvalidateFramebuffer")) break;
        if (a[0] == ~0ull) glInvalidateFramebuffer(GL_FRAMEBUFFER_, 2, att);
        else { att[0] = GL_COLOR_ATTACHMENT0_ + (GLenum)(a[0] & 7); if (S.color[a[0] & 7]) glInvalidateFramebuffer(GL_FRAMEBUFFER_, 1, att); }
        break;
    }
    case OP_CLEARTEX: {                        /* a0 texture, a4 channel mask, a5 0 float / 1 int / 2 uint, a6 whole level; blob: view, region, colour */
        Tex *t = P(a[0]);
        View v;
        int r[6];
        unsigned mask = (unsigned)a[4];
        if (!t || t->dead || !gl_has(glFramebufferTextureLayer, "glFramebufferTextureLayer")) break;
        memcpy(&v, blob, sizeof v); copy_region(blob + 24, r);
        tex_sync(t);
        t->gpu_written = 1; t->uploaded = 1;
        int level = (v.set & 0x81) == 0x81 ? v.lvl0 : 0, layer = (v.set & 0x82) == 0x82 ? v.lay0 : 0, layered = t->b.target == 2 || t->b.target == 3 || t->b.target == 4 || t->b.target == 8 || t->b.target == 9;
        if (a[6]) { r[0] = r[1] = r[2] = 0; r[3] = lvl(t->b.width, level); r[4] = lvl(t->b.height, level); r[5] = t->b.target == 2 ? lvl(t->b.depth, level) : 1; }
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER_, g_fbo_tmp[1]);
        glFramebufferTexture(GL_DRAW_FRAMEBUFFER_, GL_DEPTH_STENCIL_ATTACHMENT_, 0, 0);
        glScissorIndexed(0, r[0], r[1], r[3], r[4]);
        glColorMaski(0, mask & 1, (mask >> 1) & 1, (mask >> 2) & 1, (mask >> 3) & 1);
        for (int z = 0; z < (r[5] > 0 ? r[5] : 1); z++) {
            if (layered) glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, t->o.gl, level, (t->b.target == 2 ? 0 : layer) + r[2] + z);
            else glFramebufferTexture(GL_DRAW_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, t->o.gl, level);
            if (a[5] == 1) glClearBufferiv(GL_COLOR, 0, (const GLint *)(blob + 48)); else if (a[5] == 2) glClearBufferuiv(GL_COLOR, 0, (const GLuint *)(blob + 48)); else glClearBufferfv(GL_COLOR, 0, (const GLfloat *)(blob + 48));
        }
        glScissorIndexed(0, S.sc0[0], S.sc0[1], S.sc0[2], S.sc0[3]);
        apply_chanmask();
        glBindFramebuffer(GL_FRAMEBUFFER_, S.have_fbo ? S.fbo : 0);
        g_st.clears++;
        break;
    }
    case OP_DOWNSAMPLE_VIEW: {
        Tex *s = P(a[0]), *d = P(a[1]);
        View sv, dv;
        if (!s || !d || s->dead || d->dead) break;
        memcpy(&sv, blob, sizeof sv); memcpy(&dv, blob + 24, sizeof dv);
        int sl = (sv.set & 0x81) == 0x81 ? sv.lvl0 : 0, dl = (dv.set & 0x81) == 0x81 ? dv.lvl0 : 0;
        int sr[6] = {0, 0, 0, lvl(s->b.width, sl), lvl(s->b.height, sl), 1}, dr[6] = {0, 0, 0, lvl(d->b.width, dl), lvl(d->b.height, dl), 1};
        blit_tex(s, &sv, sr, d, &dv, dr, 0);
        break;
    }
        return 1;
    default:
        return 0;
    }
}
