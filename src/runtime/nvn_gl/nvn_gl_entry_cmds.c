/*
 * CerezaPC NVN OpenGL Backend — NVN Command Buffers, Queue & Window
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */


/* ---- command buffers: recording */
static void cmd_initialize(Ctx *c) { cb_new(A0); RET(1); }
static void cmd_finalize(Ctx *c) { CmdBuf *cb = hobj(A0, K_CMD); if (cb) { free(cb->data); free(cb); wr32(A0 + 8, 0); } }
static void cmd_add_command_memory(Ctx *c) { CmdBuf *cb = cb_get(A0); cb->cmd_size = A3; cb->cmd_used = 0; }       /* (cmdbuf, pool, offset, size): a new block replaces the current one */
static void cmd_add_control_memory(Ctx *c) { CmdBuf *cb = cb_get(A0); cb->ctrl_size = A2; cb->ctrl_used = 0; }     /* (cmdbuf, memory, size) */
static void cmd_get_command_size(Ctx *c) { RET(cb_get(A0)->cmd_size); }
static void cmd_get_control_size(Ctx *c) { RET(cb_get(A0)->ctrl_size); }
static void cmd_is_recording(Ctx *c) { RET(cb_get(A0)->recording); }
/* L1 round 2, TEST ONLY (WT_L1_TRACE=1 with WT_L1=1): for the 5 presents after the first press, every command-buffer
 * recording, submission, fence, sync wait, window acquire and present, with the guest thread name and the guest return address. */
int display_l1_trace(void); double display_l1_ms(void); const char *guest_thread_name_of(DWORD tid);
#define L1T(...) do { if (display_l1_trace()) { char l1b_[240]; snprintf(l1b_, sizeof l1b_, __VA_ARGS__); printf("l1-trace: %+8.2f %-26s lr %09llx %s%c", display_l1_ms(), guest_thread_name_of(GetCurrentThreadId()) ? guest_thread_name_of(GetCurrentThreadId()) : "?", (unsigned long long)c->x[30], l1b_, 10); } } while (0)
static void cmd_begin(Ctx *c) { L1T("begin recording cb %llx", (unsigned long long)A0); CmdBuf *cb = cb_get(A0); cb->len = 0; cb->recording = 1; cb->rec_cmd = cb->rec_ctrl = 0; cb->dispatches = 0; }
static void cmd_end(Ctx *c) {
    CmdBuf *cb = cb_get(A0);
    cb->ctrl_used += 32; cb->rec_ctrl += 32;
    uint64_t h = list_register(cb->data, cb->len, (uint32_t)cb->rec_cmd, (uint32_t)cb->rec_ctrl, (uint32_t)cb->dispatches);
    L1T("end recording cb %llx -> list %llx (%u bytes, %u dispatches)", (unsigned long long)A0, (unsigned long long)h, (unsigned)cb->len, (unsigned)cb->dispatches);
    cb->data = NULL; cb->len = cb->cap = 0; cb->recording = 0;
    RET(h);
}
static void cmd_call(Ctx *c) { uint64_t src = A2; int n = (int)A1; Cmd *m = rec(c, OP_CALL, (size_t)n * 8); memcpy(BLOB(m), P(src), (size_t)n * 8); }
static void cmd_texpool(Ctx *c) { rec(c, OP_TEXPOOL, 0)->a[0] = (uint64_t)(uintptr_t)hobj(A1, K_TPOOL); }
static void cmd_smppool(Ctx *c) { rec(c, OP_SMPPOOL, 0)->a[0] = (uint64_t)(uintptr_t)hobj(A1, K_SPOOL); }
static void cmd_program(Ctx *c) { rec(c, OP_PROGRAM, 0)->a[0] = (uint64_t)(uintptr_t)hobj(A1, K_PROG); }
static void rec_ranges(Ctx *c, uint32_t op, int single) {      /* (cmdbuf, stage, index, address, size) or (cmdbuf, stage, first, count, ranges) */
    int n = single ? 1 : (int)A3;
    uint64_t src = A4, addr = A3, size = A4;
    Cmd *m = rec(c, op, (size_t)n * 16);
    if (single) { m->a[2] = 1; memcpy(BLOB(m), &addr, 8); memcpy(BLOB(m) + 8, &size, 8); }
    else if (src) memcpy(BLOB(m), P(src), (size_t)n * 16);
    else memset(BLOB(m), 0, (size_t)n * 16);
}
static void cmd_ubo(Ctx *c) { rec_ranges(c, OP_UBO, 1); }
static void cmd_ubos(Ctx *c) { rec_ranges(c, OP_UBO, 0); }
static void cmd_ssbo(Ctx *c) { rec_ranges(c, OP_SSBO, 1); }
static void cmd_ssbos(Ctx *c) { rec_ranges(c, OP_SSBO, 0); }
static void cmd_texture(Ctx *c) { uint64_t h = A3; Cmd *m = rec(c, OP_TEXTURES, 8); m->a[2] = 1; memcpy(BLOB(m), &h, 8); }   /* (cmdbuf, stage, index, handle) */
static void cmd_textures(Ctx *c) {                      /* (cmdbuf, stage, first, count, handles) */
    int n = (int)A3;
    uint64_t src = A4;
    Cmd *m = rec(c, OP_TEXTURES, (size_t)n * 8);
    if (src) memcpy(BLOB(m), P(src), (size_t)n * 8); else memset(BLOB(m), 0, (size_t)n * 8);
}
static void cmd_vbuf(Ctx *c) { uint64_t addr = A2, size = A3; Cmd *m = rec(c, OP_VBUF, 16); m->a[1] = 1; memcpy(BLOB(m), &addr, 8); memcpy(BLOB(m) + 8, &size, 8); }   /* (cmdbuf, index, address, size) */
static void cmd_vbufs(Ctx *c) {                         /* (cmdbuf, first, count, ranges) */
    int n = (int)A2;
    uint64_t src = A3;
    Cmd *m = rec(c, OP_VBUF, (size_t)n * 16);
    if (src) memcpy(BLOB(m), P(src), (size_t)n * 16); else memset(BLOB(m), 0, (size_t)n * 16);
}
static void cmd_vattr(Ctx *c) { int n = (int)A1; uint64_t src = A2; Cmd *m = rec(c, OP_VATTR, (size_t)n * 4); if (n) memcpy(BLOB(m), P(src), (size_t)n * 4); }       /* (cmdbuf, count, states) */
static void cmd_vstream(Ctx *c) { int n = (int)A1; uint64_t src = A2; Cmd *m = rec(c, OP_VSTREAM, (size_t)n * 8); if (n) memcpy(BLOB(m), P(src), (size_t)n * 8); }   /* (cmdbuf, count, states) */
static void rec_state(Ctx *c, uint32_t op, size_t size) { uint64_t src = A1; Cmd *m = rec(c, op, 0); m->a[0] = m->a[1] = m->a[2] = 0; if (src) memcpy(m->a, P(src), size); }
static void cmd_blend(Ctx *c) { rec_state(c, OP_BLEND, 8); }
static void cmd_color(Ctx *c) { rec_state(c, OP_COLOR, 4); }
static void cmd_chanmask(Ctx *c) { rec_state(c, OP_CHANMASK, 4); }
static void cmd_multisample(Ctx *c) { rec_state(c, OP_MULTISAMPLE, 0x18); }
static void cmd_polygon(Ctx *c) { rec_state(c, OP_POLYGON, 4); }
static void cmd_depthstencil(Ctx *c) { rec_state(c, OP_DEPTHSTENCIL, 8); }
static void cmd_viewport(Ctx *c) {                      /* (cmdbuf, x, y, w, h) */
    float v[4] = {(float)(int)A1, (float)(int)A2, (float)(int)A3, (float)(int)A4};
    Cmd *m = rec(c, OP_VIEWPORTS, 16);
    m->a[0] = 0; m->a[1] = 1; memcpy(BLOB(m), v, 16);
}
static void cmd_viewports(Ctx *c) { int n = (int)A2; uint64_t src = A3; Cmd *m = rec(c, OP_VIEWPORTS, (size_t)n * 16); memcpy(BLOB(m), P(src), (size_t)n * 16); }   /* (cmdbuf, first, count, float[4] each) */
static void cmd_scissor(Ctx *c) { int v[4] = {(int)A1, (int)A2, (int)A3, (int)A4}; Cmd *m = rec(c, OP_SCISSORS, 16); m->a[0] = 0; m->a[1] = 1; memcpy(BLOB(m), v, 16); }
static void cmd_scissors(Ctx *c) { int n = (int)A2; uint64_t src = A3; Cmd *m = rec(c, OP_SCISSORS, (size_t)n * 16); memcpy(BLOB(m), P(src), (size_t)n * 16); }
static void cmd_depth_range(Ctx *c) { float v[2] = {F0, F1}; Cmd *m = rec(c, OP_DEPTHRANGES, 8); m->a[0] = 0; m->a[1] = 1; memcpy(BLOB(m), v, 8); }
static void cmd_depth_ranges(Ctx *c) { int n = (int)A2; uint64_t src = A3; Cmd *m = rec(c, OP_DEPTHRANGES, (size_t)n * 8); memcpy(BLOB(m), P(src), (size_t)n * 8); }
static void cmd_targets(Ctx *c) {                       /* (cmdbuf, count, textures[], views[], depth, depthView) */
    int n = (int)A1 < 8 ? (int)A1 : 8;
    uint64_t texs = A2, views = A3, depth = A4, dview = A5;
    TargetRef r[9];
    memset(r, 0, sizeof r);
    for (int i = 0; i < n; i++) {
        uint64_t t = texs ? rd64(texs + (uint64_t)i * 8) : 0, v = views ? rd64(views + (uint64_t)i * 8) : 0;
        r[i].tex = hobj(t, K_TEX);
        if (v) memcpy(&r[i].view, P(v), sizeof(View));
    }
    r[8].tex = hobj(depth, K_TEX);
    if (dview) memcpy(&r[8].view, P(dview), sizeof(View));
    Cmd *m = rec(c, OP_TARGETS, sizeof r);
    m->a[0] = (uint64_t)n;
    memcpy(BLOB(m), r, sizeof r);
}
static void cmd_stencil_ref(Ctx *c) { rec(c, OP_STENCIL_REF, 0); }
static void cmd_stencil_vmask(Ctx *c) { rec(c, OP_STENCIL_VMASK, 0); }
static void cmd_stencil_mask(Ctx *c) { rec(c, OP_STENCIL_MASK, 0); }
static void cmd_blend_color(Ctx *c) { uint64_t src = A1; Cmd *m = rec(c, OP_BLENDCOLOR, 16); memcpy(BLOB(m), P(src), 16); }
static void rec_float(Ctx *c, uint32_t op) { float v[3] = {F0, F1, F2}; Cmd *m = rec(c, op, 0); memcpy(m->a, v, 12); }
static void cmd_alpha_ref(Ctx *c) { rec_float(c, OP_ALPHAREF); }
static void cmd_point_size(Ctx *c) { rec_float(c, OP_POINTSIZE); }
static void cmd_line_width(Ctx *c) { rec_float(c, OP_LINEWIDTH); }
static void cmd_poly_offset(Ctx *c) { rec_float(c, OP_POLYOFFSET); }
static void cmd_rast_discard(Ctx *c) { rec(c, OP_RASTDISCARD, 0); }
static void cmd_depth_clamp(Ctx *c) { rec(c, OP_DEPTHCLAMP, 0); }
static void cmd_prim_restart(Ctx *c) { rec(c, OP_PRIMRESTART, 0); }
static void cmd_patch_size(Ctx *c) { rec(c, OP_PATCHSIZE, 0); }
static void cmd_clear_color(Ctx *c) { uint64_t src = A2; Cmd *m = rec(c, OP_CLEARCOLOR, 16); if (src) memcpy(BLOB(m), P(src), 16); else memset(BLOB(m), 0, 16); }   /* (cmdbuf, index, rgba, mask) */
static void cmd_clear_ds(Ctx *c) { float d = F0; Cmd *m = rec(c, OP_CLEARDS, 0); m->a[3] = 0; memcpy(&m->a[3], &d, 4); }   /* (cmdbuf, depth [v0], depthMask, stencilValue, stencilMask) */
static void cmd_draw_arrays(Ctx *c) { Cmd *m = rec(c, OP_DRAW_ARRAYS, 0); m->a[3] = 0; m->a[4] = 1; }              /* (cmdbuf, mode, first, count) */
static void cmd_draw_arrays_inst(Ctx *c) { rec(c, OP_DRAW_ARRAYS, 0); }                                            /* (cmdbuf, mode, first, count, baseInstance, instanceCount) */
static void cmd_draw_elements(Ctx *c) { Cmd *m = rec(c, OP_DRAW_ELEMENTS, 0); m->a[4] = 0; m->a[5] = 0; m->a[6] = 1; }   /* (cmdbuf, mode, type, count, indexBuffer) */
static void cmd_draw_elements_bv(Ctx *c) { Cmd *m = rec(c, OP_DRAW_ELEMENTS, 0); m->a[5] = 0; m->a[6] = 1; }             /* (.., baseVertex) */
static void cmd_draw_elements_inst(Ctx *c) {            /* (cmdbuf, mode, type, count, indexBuffer, baseVertex, baseInstance, instanceCount) */
    static int nlog;
    logf_limited(&nlog, 6, "nvn_gl: DrawElementsInstanced mode %d type %d count %d index %llx x5=%d x6=%d x7=%d\n", (int)A1, (int)A2, (int)A3, (unsigned long long)A4, (int)A5, (int)A6, (int)A7);
    rec(c, OP_DRAW_ELEMENTS, 0);
}
static void cmd_copy_buf_tex(Ctx *c) {                  /* (cmdbuf, buffer, texture, view, region, flags) */
    uint64_t view = A3, region = A4;
    Tex *t = hobj(A2, K_TEX);
    Cmd *m = rec(c, OP_COPY_BUF_TEX, 48);
    CmdBuf *cb = cb_get(A0);
    /* PR #14 (xtlg511): the copy takes the strides this command buffer has now (SetCopyRowStride / SetCopyImageStride), as
     * NVN does: at replay the running stride state may come from another command buffer's copies (a 320x320 upload read with
     * the 832-texel rows of a stage preview read past its buffer: the crash after a random stage choice) */
    m->a[1] = (uint64_t)(uintptr_t)t; m->a[5] = (uint64_t)cb->row_stride; m->a[6] = (uint64_t)cb->image_stride;
    memset(BLOB(m), 0, 48);
    if (view) memcpy(BLOB(m), P(view), sizeof(View));
    if (region) memcpy(BLOB(m) + 24, P(region), 24);
}
static void cmd_copy_tex_tex(Ctx *c) {                  /* (cmdbuf, src, srcView, srcRegion, dst, dstView, dstRegion, flags) */
    uint64_t sv = A2, sr = A3, dv = A5, dr = A6;
    Tex *s = hobj(A1, K_TEX), *d = hobj(A4, K_TEX);
    Cmd *m = rec(c, OP_COPY_TEX_TEX, 96);
    m->a[0] = (uint64_t)(uintptr_t)s; m->a[3] = (uint64_t)(uintptr_t)d;
    memset(BLOB(m), 0, 96);
    if (sv) memcpy(BLOB(m), P(sv), sizeof(View));
    if (sr) memcpy(BLOB(m) + 24, P(sr), 24);
    if (dv) memcpy(BLOB(m) + 48, P(dv), sizeof(View));
    if (dr) memcpy(BLOB(m) + 72, P(dr), 24);
}
static void cmd_copy_tex_buf(Ctx *c) {                  /* (cmdbuf, texture, view, region, buffer, flags) */
    uint64_t view = A2, region = A3;
    Tex *t = hobj(A1, K_TEX);
    Cmd *m = rec(c, OP_COPY_TEX_BUF, 48);
    CmdBuf *cb = cb_get(A0);
    m->a[0] = (uint64_t)(uintptr_t)t; m->a[3] = c->x[4]; m->a[5] = (uint64_t)cb->row_stride; m->a[6] = (uint64_t)cb->image_stride;   /* PR #14 (xtlg511): as cmd_copy_buf_tex */
    memset(BLOB(m), 0, 48);
    if (view) memcpy(BLOB(m), P(view), sizeof(View));
    if (region) memcpy(BLOB(m) + 24, P(region), 24);
}
static void cmd_sample_mask(Ctx *c) { rec(c, OP_SAMPLEMASK, 0); }                     /* (cmdbuf, mask) */
static void cmd_downsample(Ctx *c) { Tex *s = hobj(A1, K_TEX), *d = hobj(A2, K_TEX); Cmd *m = rec(c, OP_DOWNSAMPLE, 0); m->a[0] = (uint64_t)(uintptr_t)s; m->a[1] = (uint64_t)(uintptr_t)d; }
static void cmd_copy_buf_buf(Ctx *c) { rec(c, OP_COPY_BUF_BUF, 0); }                  /* (cmdbuf, src, dst, size, flags) */
static void cmd_update_ubo(Ctx *c) {                    /* (cmdbuf, buffer, bufferSize, offset, size, data) */
    uint64_t size = A4, src = A5;
    Cmd *m = rec(c, OP_UPDATE_UBO, (size_t)size);
    if (src) memcpy(BLOB(m), P(src), (size_t)size); else m->a[3] = 0;
}
static void cmd_clear_buffer(Ctx *c) { rec(c, OP_CLEAR_BUF, 0); }                     /* (cmdbuf, buffer, size, value) */
static void cmd_row_stride(Ctx *c) { cb_get(A0)->row_stride = (int64_t)A1; rec(c, OP_ROWSTRIDE, 0); }
static void cmd_dispatch(Ctx *c) { cb_get(A0)->dispatches++; rec(c, OP_DISPATCH, 0); }                          /* (cmdbuf, groupsX, groupsY, groupsZ) */
static void cmd_image(Ctx *c) { uint64_t h = A3; Cmd *m = rec(c, OP_IMAGES, 8); m->a[2] = 1; memcpy(BLOB(m), &h, 8); }   /* (cmdbuf, stage, index, imageHandle) */
static void cmd_images(Ctx *c) {                        /* (cmdbuf, stage, first, count, handles) */
    int n = (int)A3;
    uint64_t src = A4;
    Cmd *m = rec(c, OP_IMAGES, (size_t)n * 8);
    if (src) memcpy(BLOB(m), P(src), (size_t)n * 8); else memset(BLOB(m), 0, (size_t)n * 8);
}

/* Round 18, TEST ONLY (WT_RACECHK=1): does guest memory that submitted commands NAME (uniform / storage / vertex
 * ranges) change between nvnQueueSubmitCommands on the game's thread and the replay on the render thread? The submit
 * walks the lists and keeps a hash of every range (and the first 512 bytes of a uniform range); the back end calls
 * nvn_front_racechk at the start (phase 1) and at the end (phase 2) of the replay of the same batch, which walks them
 * again and compares. Lines "racechk:". Nothing runs without the variable. */
typedef struct RaceRec { struct RaceRec *next; int n, cap, ncs, capcs; LONG64 frame; uint64_t *h; uint8_t *copy; Range *cs; } RaceRec;      /* cs: every storage range of the batch (what a dispatch may write) */
static int race_is_storage(const RaceRec *r, const Range *g) { for (int i = 0; i < r->ncs; i++) if (g->addr < r->cs[i].addr + r->cs[i].size && r->cs[i].addr < g->addr + g->size) return 1; return 0; }
static RaceRec *g_race_head, *g_race_tail;
static SRWLOCK g_race_lock = SRWLOCK_INIT;
static LONG64 g_race_stat[3][3], g_race_batches, g_race_bad_batches[3];      /* [uniform, storage, vertex][ranges seen, changed before the replay, changed during it] */
static int racechk_env(void) { static int on = -1; if (on < 0) on = getenv("WT_RACECHK") != NULL; return on; }
static uint64_t race_fnv(const uint8_t *b, size_t n) { uint64_t h = 0xcbf29ce484222325ULL; for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001B3ULL; return h; }
static void race_walk(uint64_t handle, int depth, RaceRec *r, int phase, int *pos, int *bad) {
    size_t len = 0;
    uint8_t *data = list_lookup(handle, &len);
    if (!data) return;
    for (size_t off = 0; off + sizeof(Cmd) <= len;) {
        const Cmd *m = (const Cmd *)(data + off);
        if (m->size < sizeof(Cmd)) break;
        off += m->size;
        if (m->op == OP_CALL) { for (int i = 0; i < (int)m->a[0]; i++) { uint64_t h; memcpy(&h, BLOB(m) + i * 8, 8); if (depth < 8) race_walk(h, depth + 1, r, phase, pos, bad); } continue; }
        if (m->op != OP_UBO && m->op != OP_SSBO && m->op != OP_VBUF) continue;
        int kind = m->op == OP_UBO ? 0 : m->op == OP_SSBO ? 1 : 2, count = m->op == OP_VBUF ? (int)m->a[1] : (int)m->a[2];
        size_t cap = kind == 0 ? 65536 : kind == 1 ? 16384 : 4096;
        for (int i = 0; i < count; i++) {
            Range g;
            memcpy(&g, BLOB(m) + i * 16, 16);
            if (!g.addr || !g.size || g.addr < 0x1000) continue;
            size_t n = g.size > cap ? cap : (size_t)g.size, nc = n > 512 ? 512 : n;
            const uint8_t *p = P(g.addr);
            uint64_t h = race_fnv(p, n);
            if (phase == 0) {
                if (r->n == r->cap) { r->cap = r->cap ? r->cap * 2 : 1024; r->h = realloc(r->h, (size_t)r->cap * 8); r->copy = realloc(r->copy, (size_t)r->cap * 512); }
                r->h[r->n] = h;
                if (kind == 0) memcpy(r->copy + (size_t)r->n * 512, p, nc);
                r->n++;
                if (kind == 1) { if (r->ncs == r->capcs) { r->capcs = r->capcs ? r->capcs * 2 : 256; r->cs = realloc(r->cs, (size_t)r->capcs * sizeof(Range)); } r->cs[r->ncs++] = g; }
                continue;
            }
            int k = (*pos)++;
            if (k >= r->n) continue;
            if (phase == 1) g_race_stat[kind][0]++;
            if (r->h[k] == h) continue;
            r->h[k] = h;                                 /* phase 2 then reports only what changed during the replay */
            g_race_stat[kind][phase]++; bad[kind]++;
            static int shown, shown_cs;
            static LONG64 plain[3];
            int is_cs = kind != 0 && race_is_storage(r, &g);      /* a storage range of this batch: a dispatch's target, written by our own copy-back */
            if (kind == 2 && !is_cs) { plain[phase]++; if (plain[phase] % 200 == 1) printf("racechk: vertex ranges that are NOT a storage range of their batch and changed: %lld before the replay, %lld during it (so far)\n", (long long)plain[1], (long long)plain[2]); }
            if (is_cs ? shown_cs++ < 12 : shown < 400) {
                if (!is_cs) shown++;
                if (is_cs) printf("racechk: (a storage range of this batch) ");
                printf("racechk: frame %lld %s range %d of the batch (%s, stage/first %d, slot %d) guest %llx+%llu CHANGED %s", (long long)g_st.frames, kind == 0 ? "UNIFORM" : kind == 1 ? "storage" : "vertex", k,
                       k_op_name[m->op], (int)m->a[0], (int)(m->op == OP_VBUF ? m->a[0] : m->a[1]) + i, (unsigned long long)g.addr, (unsigned long long)g.size, phase == 1 ? "between the submit and the start of its replay" : "DURING its replay");
                if (kind == 0) {
                    const uint8_t *o = r->copy + (size_t)k * 512;
                    size_t d = 0;
                    while (d < nc && o[d] == p[d]) d++;
                    if (d < nc) { d &= ~(size_t)3; printf("; first difference at +%llu: at submit %08x %08x %08x %08x, now %08x %08x %08x %08x", (unsigned long long)d, *(const uint32_t *)(o + d), d + 8 <= nc ? *(const uint32_t *)(o + d + 4) : 0, d + 12 <= nc ? *(const uint32_t *)(o + d + 8) : 0, d + 16 <= nc ? *(const uint32_t *)(o + d + 12) : 0,
                                                       *(const uint32_t *)(p + d), d + 8 <= nc ? *(const uint32_t *)(p + d + 4) : 0, d + 12 <= nc ? *(const uint32_t *)(p + d + 8) : 0, d + 16 <= nc ? *(const uint32_t *)(p + d + 12) : 0); }
                    else printf("; the difference is after the first 512 bytes");
                    memcpy(r->copy + (size_t)k * 512, p, nc);
                }
                printf("\n");
            }
        }
    }
}
static void racechk_submit(const uint64_t *handles, int count) {      /* the game's thread */
    RaceRec *r = calloc(1, sizeof *r);
    int pos = 0, bad[3] = {0, 0, 0};
    r->frame = g_st.frames;
    for (int i = 0; i < count; i++) race_walk(handles[i], 0, r, 0, &pos, bad);
    AcquireSRWLockExclusive(&g_race_lock);
    if (g_race_tail) g_race_tail->next = r; else g_race_head = r;
    g_race_tail = r;
    ReleaseSRWLockExclusive(&g_race_lock);
}
void nvn_front_racechk(const uint64_t *handles, int count, int phase) {      /* render thread: 1 = before the replay of the oldest recorded batch, 2 = after it */
    if (!racechk_env()) return;
    AcquireSRWLockExclusive(&g_race_lock);
    RaceRec *r = g_race_head;
    if (r && phase == 2) { g_race_head = r->next; if (!g_race_head) g_race_tail = NULL; }
    ReleaseSRWLockExclusive(&g_race_lock);
    if (!r) return;
    int pos = 0, bad[3] = {0, 0, 0};
    for (int i = 0; i < count; i++) race_walk(handles[i], 0, r, phase, &pos, bad);
    for (int k = 0; k < 3; k++) if (bad[k]) g_race_bad_batches[k]++;
    if (phase == 1) g_race_batches++;
    if (phase == 2) {
        static LONG64 last;
        if (g_st.frames - last >= 300) {
            last = g_st.frames;
            printf("racechk: totals at frame %lld: %lld batches | uniform ranges %lld, changed before the replay %lld, during %lld | storage %lld / %lld / %lld | vertex (first 4 KB) %lld / %lld / %lld | batches with a changed uniform / storage / vertex range: %lld / %lld / %lld\n",
                   (long long)g_st.frames, (long long)g_race_batches, (long long)g_race_stat[0][0], (long long)g_race_stat[0][1], (long long)g_race_stat[0][2], (long long)g_race_stat[1][0], (long long)g_race_stat[1][1], (long long)g_race_stat[1][2],
                   (long long)g_race_stat[2][0], (long long)g_race_stat[2][1], (long long)g_race_stat[2][2], (long long)g_race_bad_batches[0], (long long)g_race_bad_batches[1], (long long)g_race_bad_batches[2]);
        }
        free(r->h); free(r->copy); free(r->cs); free(r);
    }
}

