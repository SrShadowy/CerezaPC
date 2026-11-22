/*
 * CerezaPC NVN OpenGL Backend — Command Buffer Execution Dispatcher
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

static void exec(const Cmd *m, int depth) {
    const uint8_t *blob = BLOB(m);
    const uint64_t *a = m->a;
    g_cur_op = k_op_name[m->op < OP_COUNT ? m->op : 0];
    if (g_cbuf_live && (m->op == OP_COPY_BUF_TEX || m->op == OP_COPY_BUF_BUF || m->op == OP_UPDATE_UBO || m->op == OP_CLEAR_BUF || m->op == OP_COPY_TEX_BUF)) compute_flush();
    switch (m->op) {
    case OP_TEXPOOL: S.tpool = P(a[0]); break;
    case OP_SMPPOOL: S.spool = P(a[0]); break;
    case OP_PROGRAM:
        for (int s = 0; s < 6; s++) if (a[1] & (1u << s)) { Prog *p = P(a[0]); S.prog[s] = p && !p->dead && p->st[s].state ? p : NULL; }
        break;
    case OP_UBO: case OP_SSBO: {
        int stage = (int)a[0] % 6, first = (int)a[1], count = (int)a[2], max = m->op == OP_UBO ? 16 : 32;
        Range *dst = m->op == OP_UBO ? S.ubo[stage] : S.ssbo[stage];
        for (int i = 0; i < count && first + i < max; i++) memcpy(&dst[first + i], blob + i * 16, 16);
        break;
    }
    case OP_TEXTURES: {
        int stage = (int)a[0] % 6, first = (int)a[1], count = (int)a[2];
        for (int i = 0; i < count && first + i < 32; i++) {
            uint64_t h;
            memcpy(&h, blob + i * 8, 8);
            S.nvn_tex[stage][first + i] = h;
            uint32_t dims[4] = {0, 0, 0, 0};
            int isint = 0;
            unsigned u = (unsigned)(first + i);
            { LONG64 pf0 = pf_now(); HS_IN("texture handle (view, sampler, bindless handle)", 0); S.gl_tex[stage][4 + u] = resolve_handle(S.tpool, S.spool, h, dims, &isint); HS_OUT(); pf_add(PF_HANDLE, pf0); }
            memcpy(&S.gl_tex[stage][48 + 2 * u], dims, 16);
            S.tex_int[stage] = (S.tex_int[stage] & ~(1u << u)) | ((uint32_t)(isint != 0) << u);
            S.tex_sint[stage] = (S.tex_sint[stage] & ~(1u << u)) | ((uint32_t)(isint == 2) << u);
        }
        S.tex_dirty[stage] = 1;
        break;
    }
    case OP_VBUF:
        for (int i = 0; i < (int)a[1] && (int)a[0] + i < 32; i++) memcpy(&S.vbuf[a[0] + i], blob + i * 16, 16);
        break;
    case OP_VATTR:
        S.nattr = (int)a[0] < 32 ? (int)a[0] : 32;
        memcpy(S.vattr, blob, (size_t)S.nattr * 4);
        break;
    case OP_VSTREAM:
        for (int i = 0; i < (int)a[0] && i < 32; i++) memcpy(&S.vstream[i], blob + i * 8, 8);
        break;
    case OP_BLEND: {
        const uint8_t *b = (const uint8_t *)&a[0];
        glBlendFuncSeparatei(b[0] & 7, blend_func(b[1]), blend_func(b[2]), blend_func(b[3]), blend_func(b[4]));
        glBlendEquationSeparatei(b[0] & 7, blend_eq(b[5]), blend_eq(b[6]));
        if (b[7]) {                            /* advanced blend equation (NV_blend_equation_advanced) instead of the functions above */
            static const uint16_t adv[0x33] = {0, 0, 0, 0, 0, 0 /* ZERO */, 0x9286, 0x9287, 0x9288, 0x9289, 0x928A, 0x928B, 0x928C, 0x928D, 0x928E, 0x928F, 0x1506, 0x9291, 0x92B1, 0x92B2, 0x9292,
                                               0x9294, 0x9295, 0x9296, 0x9297, 0x9298, 0x9299, 0x929A, 0x929B, 0x929C, 0x929E, 0x929F, 0x92B3, 0x92A0, 0x92A1, 0x150A, 0x92A3, 0x92B4, 0x92A4,
                                               0x92A5, 0x92A6, 0x92A7, 0x92A8, 0x92A9, 0x1903, 0x1904, 0x1905, 0x92AD, 0x92AE, 0x92AF, 0x92B0};
            if (b[7] < 0x33 && gl_has(glBlendEquationi, "glBlendEquationi") && gl_has(glBlendParameteriNV, "glBlendParameteriNV")) {
                glBlendParameteriNV(0x9280 /* BLEND_PREMULTIPLIED_SRC_NV */, (b[0] >> 5) & 1);
                glBlendParameteriNV(0x9281 /* BLEND_OVERLAP_NV */, 0x9282 + ((b[0] >> 3) & 3));
                glBlendEquationi(b[0] & 7, adv[b[7]]);
            }
        }
        break;
    }
    case OP_COLOR: {
        const uint8_t *b = (const uint8_t *)&a[0];
        for (unsigned i = 0; i < 8; i++) { if (b[0] & (1u << i)) glEnablei(GL_BLEND, i); else glDisablei(GL_BLEND, i); }
        if (b[1] != 3) { glEnable(GL_COLOR_LOGIC_OP); glLogicOp(GL_CLEAR + (b[1] & 15)); } else glDisable(GL_COLOR_LOGIC_OP);
        S.alpha_func = b[2];
        break;
    }
    case OP_CHANMASK: S.chanmask = (uint32_t)a[0]; apply_chanmask(); break;
    case OP_MULTISAMPLE: {
        const uint8_t *b = (const uint8_t *)&a[0];
        if (b[0]) glEnable(GL_MULTISAMPLE_); else glDisable(GL_MULTISAMPLE_);
        if (b[1]) glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE_); else glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE_);
        memcpy(S.ms, b, 24);
        if (b[3] || b[5] || S.ms_ext) apply_multisample();
        break;
    }
    case OP_POLYGON: {
        const uint8_t *b = (const uint8_t *)&a[0];
        static const GLenum face[4] = {0, GL_FRONT, GL_BACK, GL_FRONT_AND_BACK};
        if (b[0] & 3) { glEnable(GL_CULL_FACE); glCullFace(face[b[0] & 3]); } else glDisable(GL_CULL_FACE);
        glFrontFace((b[1] != 0) != (g_dbg_flipface != 0) ? GL_CCW : GL_CW);       /* see the note on winding at nvn_prim */
        glPolygonMode(GL_FRONT_AND_BACK, GL_POINT + (b[2] < 3 ? b[2] : 2));
        g_fd_poly = b[0] | (unsigned)b[2] << 8;
        if (b[3] & 1) glEnable(GL_POLYGON_OFFSET_POINT); else glDisable(GL_POLYGON_OFFSET_POINT);
        if (b[3] & 2) glEnable(GL_POLYGON_OFFSET_LINE); else glDisable(GL_POLYGON_OFFSET_LINE);
        if (b[3] & 4) glEnable(GL_POLYGON_OFFSET_FILL); else glDisable(GL_POLYGON_OFFSET_FILL);
        break;
    }
    case OP_DEPTHSTENCIL: {
        uint64_t d = a[0];
        S.ds = d;
        if (d & 1) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
        glDepthMask((d >> 1) & 1);
        glDepthFunc(nvn_func((unsigned)(d >> 4) & 15));
        if (d & 4) glEnable(GL_STENCIL_TEST); else glDisable(GL_STENCIL_TEST);
        glStencilOpSeparate(GL_FRONT, stencil_op((unsigned)(d >> 16) & 15), stencil_op((unsigned)(d >> 20) & 15), stencil_op((unsigned)(d >> 24) & 15));
        glStencilOpSeparate(GL_BACK, stencil_op((unsigned)(d >> 28) & 15), stencil_op((unsigned)(d >> 32) & 15), stencil_op((unsigned)(d >> 36) & 15));
        S.stencil_dirty = 1;
        break;
    }
    case OP_VIEWPORTS:
        for (int i = 0; i < (int)a[1] && (int)a[0] + i < 16; i++) { float v[4]; memcpy(v, blob + i * 16, 16); glViewportIndexedf((GLuint)a[0] + (GLuint)i, v[0], v[1], v[2], v[3]); }
        break;
    case OP_SCISSORS:
        if (g_dbg_noscissor) break;
        for (int i = 0; i < (int)a[1] && (int)a[0] + i < 16; i++) {
            int v[4];
            memcpy(v, blob + i * 16, 16);
            glScissorIndexed((GLuint)a[0] + (GLuint)i, v[0], v[1], v[2] < 0 ? 0 : v[2], v[3] < 0 ? 0 : v[3]);
            if ((int)a[0] + i == 0) { S.sc0[0] = v[0]; S.sc0[1] = v[1]; S.sc0[2] = v[2] < 0 ? 0 : v[2]; S.sc0[3] = v[3] < 0 ? 0 : v[3]; }
        }
        break;
    case OP_DEPTHRANGES:
        for (int i = 0; i < (int)a[1] && (int)a[0] + i < 16; i++) { float v[2]; memcpy(v, blob + i * 8, 8); glDepthRangeIndexed((GLuint)a[0] + (GLuint)i, v[0], v[1]); }
        break;
    case OP_TARGETS: set_targets((int)a[0], (const TargetRef *)blob, (const TargetRef *)blob + 8); if (S.ms_ext & 8) apply_multisample(); break;
    case OP_STENCIL_REF: case OP_STENCIL_VMASK: case OP_STENCIL_MASK: {
        int *dst = m->op == OP_STENCIL_REF ? S.sref : m->op == OP_STENCIL_VMASK ? S.svmask : S.swmask;
        if (a[0] & 1) dst[0] = (int)a[1];
        if (a[0] & 2) dst[1] = (int)a[1];
        S.stencil_dirty = 1;
        break;
    }
    case OP_BLENDCOLOR: { float v[4]; memcpy(v, blob, 16); glBlendColor(v[0], v[1], v[2], v[3]); break; }
    case OP_ALPHAREF: memcpy(&S.alpha_ref, &a[0], 4); break;                       /* applied per draw (draw_prepare) */
    case OP_POINTSIZE: { float v; memcpy(&v, &a[0], 4); glPointSize(v); break; }
    case OP_LINEWIDTH: { float v; memcpy(&v, &a[0], 4); glLineWidth(v); break; }
    case OP_POLYOFFSET: { float v[3]; memcpy(v, &a[0], 12); glPolygonOffsetClamp(v[0], v[1], v[2]); break; }      /* (factor, units, clamp) */
    case OP_SAMPLEMASK: if ((uint32_t)a[0] == 0xffffffffu) glDisable(0x8E51); else { glEnable(0x8E51); glSampleMaski(0, (GLbitfield)a[0]); } break;
    case OP_RASTDISCARD: g_fd_rdisc = a[0] & 1; if (a[0] & 1) glEnable(GL_RASTERIZER_DISCARD_); else glDisable(GL_RASTERIZER_DISCARD_); break;
    case OP_DEPTHCLAMP: g_fd_dclamp = a[0] & 1; if (a[0] & 1) glEnable(GL_DEPTH_CLAMP_); else glDisable(GL_DEPTH_CLAMP_); break;
    case OP_PRIMRESTART: if (a[0] & 1) { glEnable(GL_PRIMITIVE_RESTART_); glPrimitiveRestartIndex((GLuint)a[1]); } else glDisable(GL_PRIMITIVE_RESTART_); break;
    case OP_PATCHSIZE: glPatchParameteri(GL_PATCH_VERTICES_, (GLint)a[0]); break;
    case OP_CLEARCOLOR: {
        float v[4];
        unsigned i = (unsigned)a[0] & 7, mask = (unsigned)a[2];
        if (!S.have_fbo || S.render_off) break;
        memcpy(v, blob, 16);
        glColorMaski(i, mask & 1, (mask >> 1) & 1, (mask >> 2) & 1, (mask >> 3) & 1);
        if (a[5] == 1) glClearBufferiv(GL_COLOR, (GLint)i, (const GLint *)v);              /* ClearColori / ClearColorui say what the four words are */
        else if (a[5] == 2) glClearBufferuiv(GL_COLOR, (GLint)i, (const GLuint *)v);
        else
        {
            Fmt f;
            int isint = S.color[i] && fmt_get(S.color[i]->b.format, &f) && f.kind == 0 && (f.format == 0x8D94 || f.format == 0x8228 || f.format == 0x8D98 || f.format == 0x8D99);
            if (!isint) glClearBufferfv(GL_COLOR, (GLint)i, v);      /* NVN passes the same four words for ClearColori / ClearColorui */
            else if (f.type == 0x1400 || f.type == 0x1402 || f.type == 0x1404) glClearBufferiv(GL_COLOR, (GLint)i, (const GLint *)v);
            else glClearBufferuiv(GL_COLOR, (GLint)i, (const GLuint *)v);
        }
        apply_chanmask();
        g_st.clears++; g_frame_clears++;
        break;
    }
    case OP_CLEARDS: {
        float depth;
        GLbitfield bits = (a[0] & 1 ? GL_DEPTH_BUFFER_BIT : 0) | ((uint32_t)a[2] ? GL_STENCIL_BUFFER_BIT : 0);
        if (!S.have_fbo || !bits || S.render_off) break;
        memcpy(&depth, &a[3], 4);
        glDepthMask(GL_TRUE);
        glStencilMaskSeparate(GL_FRONT_AND_BACK, (GLuint)a[2]);
        glClearDepth(depth);
        glClearStencil((GLint)a[1]);
        glClear(bits);
        glDepthMask((S.ds >> 1) & 1);
        S.stencil_dirty = 1;
        g_st.clears++; g_frame_clears++;
        break;
    }
    case OP_DRAW_ARRAYS: {
        LONG64 pf0 = pf_now();
        int ok;
        { HS_IN("draw state (pipeline, bindings)", 0); ok = draw_prepare(); HS_OUT(); }
        pf_add(PF_PREP, pf0);
        if (g_draw_tag) dt_line("gl", g_draw_tag, g_dt_idx++, ok, (unsigned)a[0], -1, (int)a[2], 0, (long long)a[1], (unsigned)a[3], (unsigned)a[4], S.prog, S.nattr, S.vattr, S.vbuf, (const uint32_t *)S.vstream, S.ubo, S.ssbo, dt_host);
        if (!ok) { g_st.draws_skipped++; g_frame_skipped++; break; }
        if (drawlog_now()) printf("  DrawArrays mode %d first %d count %d base instance %d instances %d%c", (int)a[0], (int)a[1], (int)a[2], (int)a[3], (int)a[4], 10);
        drawlog_begin();
        first_draw_warm();
        pf0 = pf_now();
        g_fd_prim = (unsigned)a[0]; g_fd_count = (unsigned)a[2];
        { HS_IN("draw call (driver)", 0); glDrawArraysInstancedBaseInstance(nvn_prim((unsigned)a[0]), (GLint)a[1], (GLsizei)a[2], (GLsizei)a[4], (GLuint)a[3]); HS_OUT(); }
        pf_add(PF_DRAWCALL, pf0);
        if (g_hitch_ms) hitch_draw(pf0);
        drawlog_end();
        draw_shot();
        g_st.draws++; g_frame_draws++; count_dummy_samples();
        break;
    }
    case OP_DRAW_ELEMENTS: {
        static const GLenum itype[3] = {GL_UNSIGNED_BYTE, GL_UNSIGNED_SHORT, GL_UNSIGNED_INT};
        unsigned t = (unsigned)a[1] < 3 ? (unsigned)a[1] : 1;
        int count = (int)a[2];
        LONG64 pf0 = pf_now();
        int ok;
        { HS_IN("draw state (pipeline, bindings)", 0); ok = count > 0 && a[3] && draw_prepare(); HS_OUT(); }
        if (g_draw_tag) dt_line("gl", g_draw_tag, g_dt_idx++, ok, (unsigned)a[0], (int)t, count, a[3], (long long)(int32_t)a[4], (unsigned)a[5], (unsigned)a[6], S.prog, S.nattr, S.vattr, S.vbuf, (const uint32_t *)S.vstream, S.ubo, S.ssbo, dt_host);
        if (!ok) { pf_add(PF_PREP, pf0); g_st.draws_skipped++; g_frame_skipped++; break; }
        size_t off = arena_put(a[3], (uint64_t)count << t);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER_, g_arena);
        pf_add(PF_PREP, pf0);
        if (drawlog_now()) printf("  DrawElements mode %d type %d count %d base vertex %d base instance %d instances %d%c", (int)a[0], (int)t, count, (int)a[4], (int)a[5], (int)a[6], 10);
        if (getenv("WT_DRAWSHOT_CLEAR") && getenv("WT_DRAWSHOT") && g_st.frames == atoi(getenv("WT_DRAWSHOT"))) { glDisable(GL_SCISSOR_TEST); glClearColor(0, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT); glEnable(GL_SCISSOR_TEST); }
        drawlog_begin();
        first_draw_warm();
        pf0 = pf_now();
        g_fd_prim = (unsigned)a[0]; g_fd_count = (unsigned)count;
        { HS_IN("draw call (driver)", 0); glDrawElementsInstancedBaseVertexBaseInstance(nvn_prim((unsigned)a[0]), count, itype[t], (const void *)off, (GLsizei)a[6], (GLint)a[4], (GLuint)a[5]); HS_OUT(); }
        pf_add(PF_DRAWCALL, pf0);
        if (g_hitch_ms) hitch_draw(pf0);
        drawlog_end();
        draw_shot();
        g_st.draws++; g_frame_draws++; count_dummy_samples();
        break;
    }
    if (exec_copy_clear(m, a, blob)) break;
    case OP_DRAW_INDIRECT: {                   /* a0 mode, a1 index type, a2 index buffer, a3 indirect data, a4 draws (or the maximum), a5 stride, a6 bit 0 elements, bit 1 count read from memory */
        static const GLenum itype[3] = {GL_UNSIGNED_BYTE, GL_UNSIGNED_SHORT, GL_UNSIGNED_INT};
        unsigned t = (unsigned)a[1] < 3 ? (unsigned)a[1] : 1, n = (unsigned)a[4], stride = (unsigned)a[5];
        int elements = (int)(a[6] & 1);
        compute_flush();                       /* the indirect data may have been written by a dispatch */
        if (a[6] & 2) { uint64_t param; memcpy(&param, blob, 8); uint32_t cnt = param ? rd32(param) : 0; if (cnt < n) n = cnt; }
        if (!stride) stride = elements ? 20 : 16;
        for (unsigned k = 0; k < n && a[3]; k++) {
            uint32_t d[5];                     /* arrays: count, instances, first, base instance; elements: count, instances, first index, base vertex, base instance */
            memcpy(d, P(a[3] + (uint64_t)k * stride), elements ? 20 : 16);
            if (!d[0] || !d[1]) continue;
            if (!draw_prepare()) { g_st.draws_skipped++; g_frame_skipped++; continue; }
            if (elements) {
                if (!a[2]) continue;
                size_t off = arena_put(a[2] + ((uint64_t)d[2] << t), (uint64_t)d[0] << t);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER_, g_arena);
                glDrawElementsInstancedBaseVertexBaseInstance(nvn_prim((unsigned)a[0]), (GLsizei)d[0], itype[t], (const void *)off, (GLsizei)d[1], (GLint)d[3], d[4]);
            } else glDrawArraysInstancedBaseInstance(nvn_prim((unsigned)a[0]), (GLint)d[2], (GLsizei)d[0], (GLsizei)d[1], d[3]);
            g_st.draws++; g_frame_draws++; count_dummy_samples();
        }
        break;
    }
    case OP_DISPATCH_INDIRECT: {
        uint32_t g[3] = {0, 0, 0};
        compute_flush();
        if (a[0]) memcpy(g, P(a[0]), 12);
        compute_dispatch(g[0], g[1], g[2]);
        break;
    }
    case OP_RENDER_ENABLE:                     /* a1 = 0: a0 is the switch; otherwise mode + 1 and a2 the address of two counters (16 bytes each) to compare */
        if (!a[1]) S.render_off = !(a[0] & 1);
        else { compute_flush(); int eq = a[2] && rd64(a[2]) == rd64(a[2] + 16); S.render_off = a[1] == 1 ? !eq : eq; }
        break;
    case OP_COUNTER_RESET: counter_stop((int)a[0]); if (a[0] < 17) g_counter[a[0]].acc = 0; counter_start((int)a[0]); break;
    case OP_COUNTER_REPORT: {                  /* (type, address of an NVNcounterData {counter, timestamp}) */
        uint64_t d[2] = {0, now_ns()};
        int type = (int)a[0];
        if (type > 0 && type < 16 && counter_target(type)) { counter_stop(type); d[0] = g_counter[type].acc; counter_start(type); }
        if (a[1]) { compute_flush(); memcpy(P(a[1]), d, 16); g_arena_gen++; }
        break;
    }
    case OP_REPORT_VALUE: if (a[1]) { uint64_t d[2] = {(uint32_t)a[0], now_ns()}; compute_flush(); memcpy(P(a[1]), d, 16); g_arena_gen++; } break;
    case OP_FENCE: if (a[0]) fence_now(P(a[0]), (int)a[2]); break;
    case OP_WAITSYNC: { SyncObj *o = P(a[0]); if (o && o->s && !o->dead) glWaitSync(o->s, 0, 0xFFFFFFFFFFFFFFFFull); break; }
    case OP_EVENT_SIGNAL: event_signal_at(a[0], (int)a[1], (uint32_t)a[4]); break;
    case OP_EVENT_WAIT: {                      /* the queue stops until the event's value equals (mode 0) or has reached (mode 1, wrapping) the value */
        static int nlog;
        uint32_t want = (uint32_t)a[2];
        DWORD t0 = GetTickCount();
        while (a[0]) {
            uint32_t v = rd32(a[0]);
            if (a[1] == 0 ? v == want : (int32_t)(v - want) >= 0) break;
            if (GetTickCount() - t0 > 5000) { logf_limited(&nlog, 10, "nvn_gl: WaitEvent: the event at %llx still holds %u after 5 s (waiting for %s %u); continuing\n", (unsigned long long)a[0], v, a[1] ? ">=" : "==", want); break; }
            Sleep(0);
        }
        break;
    }
    case OP_DRAW_TEXTURE: {                    /* nvn_c4.c: glDrawTextureNV with the depth, stencil and depth bounds tests off */
        GLuint tex = 0, smp = 0;
        static int nlog;
        if (!S.have_fbo || S.render_off) break;
        if (!resolve_names(S.tpool, S.spool, a[0], &tex, &smp)) { logf_limited(&nlog, 20, "nvn_gl: DrawTexture with handle 0x%llx: no such texture in the bound texture pool; nothing to draw\n", (unsigned long long)a[0]); break; }
        if (!nvn_c4_draw_texture_gl(tex, smp, (const NvnC4DrawTexture *)blob, S.alpha_func, S.alpha_ref)) {
            printf("nvn: stopping: nvnCommandBufferDrawTexture with a texture view that is not 2D or rectangle: what the GPU does is not established\n");
            fflush(stdout);
            report_and_exit(6);
        }
        g_st.draws++; g_frame_draws++;
        break;
    }
    case OP_COVMODTABLE:
        if (!gl_has(glCoverageModulationTableNV, "glCoverageModulationTableNV")) break;
        if (a[0]) { glEnable(0x9331 /* COVERAGE_MODULATION_TABLE_NV */); glCoverageModulationTableNV(16, (const GLfloat *)blob); } else glDisable(0x9331);
        break;
    case OP_DEBUG:
        if (!gl_has(glPushDebugGroup, "glPushDebugGroup")) break;
        if (a[0] == 0) { if (S.debug_depth < 60) { glPushDebugGroup(0x824A /* DEBUG_SOURCE_APPLICATION */, (GLuint)a[1], -1, (const char *)blob); S.debug_depth++; } }
        else if (a[0] == 1) { if (S.debug_depth > 0) { glPopDebugGroup(); S.debug_depth--; } }
        else glDebugMessageInsert(0x824A, 0x8268 /* DEBUG_TYPE_MARKER */, (GLuint)a[1], 0x826B /* DEBUG_SEVERITY_NOTIFICATION */, -1, (const char *)blob);
        break;
    case OP_DISPATCH: { LONG64 pf0 = pf_now(); HS_IN("compute dispatch", 0); compute_dispatch((unsigned)a[0], (unsigned)a[1], (unsigned)a[2]); HS_OUT(); pf_add(PF_DISPATCH, pf0); break; }
    case OP_IMAGES: {
        int stage = (int)a[0] % 6, first = (int)a[1], count = (int)a[2];
        for (int i = 0; i < count && first + i < 8; i++) memcpy(&S.nvn_img[stage][first + i], blob + i * 8, 8);
        break;
    }
    case OP_CALL:
        for (int i = 0; i < (int)a[0]; i++) { uint64_t h; memcpy(&h, blob + i * 8, 8); if (depth < 8) replay(h, depth + 1); }
        break;
    }
    if (g_debug) {
        static int nlog;
        GLenum e = glGetError();
        if (e) { g_st.gl_errors++; logf_limited(&nlog, 60, "nvn_gl: GL error 0x%x after %s\n", e, g_cur_op); }
    }
}
static void replay(uint64_t handle, int depth) {
    size_t len = 0;
    uint8_t *data = list_lookup(handle, &len);
    static int nlog;
    if (!data) { g_st.stale++; logf_limited(&nlog, 10, "nvn_gl: command handle %llx is unknown or expired\n", (unsigned long long)handle); return; }
    for (size_t off = 0; off + sizeof(Cmd) <= len;) {
        const Cmd *m = (const Cmd *)(data + off);
        if (m->size < sizeof(Cmd)) break;
        exec(m, depth);
        off += m->size;
    }
}

