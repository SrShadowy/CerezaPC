/*
 * CerezaPC NVN OpenGL Backend — Vulkan Front-end Seam & Import Dispatcher
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

long long nvn_front_frame_next(void) { return (long long)g_st.frames + 1; }
/* V1 session 5: compute outputs of the two back ends compared OFFLINE (tests/vk5_ccmp.py). WT_COMPUTE_CMP=<folder>: every
 * dispatch is named by a hash of what it reads from guest memory (machine code, group counts, every bound uniform buffer,
 * every bound storage buffer it does not write; of the written ones the size); when what it wrote has landed in guest memory
 * the written ranges go to <folder>/<hash>_<storage index>.bin (the first WT_COMPUTE_CMP_N distinct hashes, default 600).
 * Two runs (vk, gl) that met the same inputs wrote files of the same name. Render thread only. */
static struct { uint64_t h, addr, size; int n; } g_ccmp_pend[512];
static int g_ccmp_npend, g_ccmp_on = -1, g_ccmp_left;
static uint64_t g_ccmp_seen[4096];
static const char *g_ccmp_dir;
static uint64_t ccmp_hash(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) { uint64_t w; memcpy(&w, b + i, 8); h = (h ^ w) * 0x9E3779B97F4A7C15ULL; h ^= h >> 29; }
    for (; i < n; i++) h = (h ^ b[i]) * 0x100000001B3ULL;
    return h;
}
void nvn_front_ccmp_dispatch(const Range *ubo, const Range *ssbo, uint32_t written, const uint8_t *code, int code_len, unsigned gx, unsigned gy, unsigned gz) {
    if (g_ccmp_on < 0) { g_ccmp_dir = getenv("WT_COMPUTE_CMP"); g_ccmp_on = g_ccmp_dir != NULL; g_ccmp_left = getenv("WT_COMPUTE_CMP_N") ? atoi(getenv("WT_COMPUTE_CMP_N")) : 600; if (g_ccmp_on) CreateDirectoryA(g_ccmp_dir, NULL); }
    if (!g_ccmp_on || g_ccmp_left <= 0 || !code || code_len <= 0) return;
    uint32_t g[3] = {gx, gy, gz};
    uint64_t h = ccmp_hash(0xcbf29ce484222325ULL, code, (size_t)code_len);
    h = ccmp_hash(h, g, sizeof g);
    for (int n = 0; n < 16; n++) if (ubo[n].addr && ubo[n].size) { h = ccmp_hash(h ^ (uint64_t)(n + 1), P(ubo[n].addr), (size_t)ubo[n].size); }
    for (int n = 0; n < 32; n++) {
        if (!ssbo[n].addr || !ssbo[n].size) continue;
        /* WT_COMPUTE_CMP_MODE=1: storage buffers enter by SIZE only, written or not. Needed for skinning program #16: its
         * assembly text (OpenGL) declares storage 2 written, the translated machine code (Vulkan) 0, 1 and 2, so the
         * default naming never matches between the two. A false match (same sizes, other contents) shows as a difference. */
        static int mode = -1;
        if (mode < 0) mode = getenv("WT_COMPUTE_CMP_MODE") ? atoi(getenv("WT_COMPUTE_CMP_MODE")) : 0;
        if (mode == 1 || (written >> n & 1)) h = ccmp_hash(h ^ (uint64_t)(n + 101), &ssbo[n].size, 8);
        else h = ccmp_hash(h ^ (uint64_t)(n + 201), P(ssbo[n].addr), (size_t)ssbo[n].size);
    }
    unsigned slot = (unsigned)(h >> 17) & 4095;
    if (g_ccmp_seen[slot] == h) return;
    g_ccmp_seen[slot] = h;
    g_ccmp_left--;
    for (int n = 0; n < 32; n++) if ((written >> n & 1) && ssbo[n].addr && ssbo[n].size && g_ccmp_npend < 512) { g_ccmp_pend[g_ccmp_npend].h = h; g_ccmp_pend[g_ccmp_npend].addr = ssbo[n].addr; g_ccmp_pend[g_ccmp_npend].size = ssbo[n].size; g_ccmp_pend[g_ccmp_npend++].n = n; }
}
void nvn_front_ccmp_landed(void) {
    for (int i = 0; i < g_ccmp_npend; i++) {
        char path[400];
        snprintf(path, sizeof path, "%s/%016llx_%d.bin", g_ccmp_dir, (unsigned long long)g_ccmp_pend[i].h, g_ccmp_pend[i].n);
        FILE *fp = fopen(path, "wb");
        if (fp) { fwrite(P(g_ccmp_pend[i].addr), 1, (size_t)g_ccmp_pend[i].size, fp); fclose(fp); }
    }
    g_ccmp_npend = 0;
}
long long nvn_front_frame_end(long long draws, long long skipped, long long clears) {
    LONG64 frame = g_st.frames + 1;
    pf_frame_mark(frame);
    g_joblog_cur = frame;
    g_st.frames = frame;
    if (frame <= 3 || frame % 600 == 0 || draws != 0 && g_logn < 40 && (g_logn++, 1))
        printf("nvn_vk: frame %lld: %lld draws (%lld skipped), %lld clears | totals: %lld lists, %lld textures, %lld uploads (%lld MB)\n", (long long)frame, draws, skipped, clears,
               (long long)g_st.lists, (long long)g_st.tex_created, (long long)g_st.tex_uploads, (long long)(g_st.tex_bytes >> 20));
    {   static ULONGLONG t0;
        static LONG64 d0;
        if (frame % 300 == 0) {
            ULONGLONG now = GetTickCount64();
            if (t0 && now > t0) printf("nvn_vk: frames %lld..%lld: %.1f fps, %lld draws per frame\n", (long long)frame - 300, (long long)frame, 300000.0 / (double)(now - t0), (long long)(g_st.draws - d0) / 300);
            t0 = now; d0 = g_st.draws;
        }
    }
    fflush(stdout);
    g_prev_frame_draws = draws;
    input_frame_draws((int)draws);
    list_collect();
    return (long long)frame;
}
void nvn_front_take_dead(void (*drop)(int kind, void *host)) {
    if (!g_dead_n) return;
    EnterCriticalSection(&g_dead_lock);
    for (int i = 0; i < g_dead_n; i++) {
        drop(g_dead[i].kind, g_dead[i].p);
        if (g_dead[i].kind == K_PROG) { Prog *p = g_dead[i].p; for (int s = 0; s < 6; s++) { free(p->st[s].text); memset(&p->st[s], 0, sizeof p->st[s]); } }
    }
    g_dead_n = 0;
    LeaveCriticalSection(&g_dead_lock);
}
void nvn_front_count(int what, long long n) {
    switch (what) { case 0: g_st.draws += n; break; case 1: g_st.draws_skipped += n; break; case 2: g_st.clears += n; break; case 3: g_st.submits += n; break; case 5: g_st.tex_created += n; break; }
}
int nvn_front_clip_modes(void) { return g_origin_mode | g_depth_mode << 8; }
const char *nvn_front_op_name(unsigned op) { return k_op_name[op < OP_COUNT ? op : 0]; }
void *nvn_front_hwnd(void) { return g_hwnd; }
static void job_vk_shutdown(void *arg) { (void)arg; nvn_vk_shutdown(); }
/* At exit (nvn_gl_report): the render thread destroys the Vulkan objects. It is given 3 s: a render thread that is held
 * in a job at that moment is left alone (the process is ending) and that is said. */
static void vk_shutdown_at_exit(void) {
    static Job j;
    if (GetCurrentThreadId() == g_render_tid) { nvn_vk_shutdown(); return; }
    j.fn = job_vk_shutdown; j.arg = NULL; j.next = NULL; j.done = CreateEventA(NULL, FALSE, FALSE, NULL);
    EnterCriticalSection(&g_job_lock);
    if (g_job_tail) g_job_tail->next = &j; else g_job_head = &j;
    g_job_posted_n++;
    g_job_tail = &j;
    LeaveCriticalSection(&g_job_lock);
    SetEvent(g_job_event);
    /* Session 13: the event is set when the job has FINISHED, not when it is taken, and the job writes the pipeline cache
     * (0.3-0.7 s read-out + 1-2 s file for 0.9 GB, more on a busy PC): 3 s was too short and the old line ("did not take
     * the job") was printed while the shutdown was running; the process then left with the cache half written. Now: 60 s. */
    if (WaitForSingleObject(j.done, 3000) != WAIT_OBJECT_0) {
        LONG64 t0 = GetTickCount64();
        printf("nvn_vk: shutdown still running after 3 s (the pipeline cache is being written); waiting for it, at most 60 s\n"); fflush(stdout);
        if (WaitForSingleObject(j.done, 60000) != WAIT_OBJECT_0) printf("nvn_vk: shutdown NOT finished after 63 s: the render thread is held or never took the job\n");
        else printf("nvn_vk: shutdown finished %.1f s after the first 3 s\n", (double)(GetTickCount64() - t0) / 1000.0);
        fflush(stdout);
    }
}

/* nvnBufferFlushMappedRange / nvnMemoryPoolFlushMappedRange (nvn_stub.c): the CPU wrote this memory. Textures stored there are read again. */
Tex *nvn_front_tex_first(void) { return g_all_tex; }
/* [witchtime] The game flushes many ranges a frame from two threads (B3: 83-96 % of MainDraw's and Flush's busy time went
 * into walking every texture ever made). The live textures with memory, sorted by address (lo), with the running
 * maximum of their ends: a flush finds the last span starting before its end and walks back while that maximum still
 * reaches its start. Rebuilt when a texture is made (the list head moved) or finalized (g_tex_dead_gen).
 * WT_TEXSPAN_CHECK=1: every flush is checked against the plain walk (test). */
typedef struct { uintptr_t lo, hi, maxhi; Tex *t; } TexSpan;
static TexSpan *g_span;
static int g_span_n, g_span_cap;
static Tex *g_span_head;
static LONG g_span_gen = -1;
static SRWLOCK g_span_lock = SRWLOCK_INIT;
static int span_cmp(const void *a, const void *b) { uintptr_t x = ((const TexSpan *)a)->lo, y = ((const TexSpan *)b)->lo; return x < y ? -1 : x > y; }
static void span_rebuild(Tex *head, LONG gen) {
    g_span_n = 0;
    for (Tex *t = head; t; t = t->all_next) {
        if (t->dead || !t->mem || !t->storage) continue;
        if (g_span_n == g_span_cap) { g_span_cap = g_span_cap ? g_span_cap * 2 : 4096; g_span = realloc(g_span, sizeof *g_span * (size_t)g_span_cap); }
        g_span[g_span_n].lo = (uintptr_t)t->mem; g_span[g_span_n].hi = (uintptr_t)t->mem + t->storage; g_span[g_span_n++].t = t;
    }
    qsort(g_span, (size_t)g_span_n, sizeof *g_span, span_cmp);
    for (int i = 0; i < g_span_n; i++) g_span[i].maxhi = i && g_span[i - 1].maxhi > g_span[i].hi ? g_span[i - 1].maxhi : g_span[i].hi;
    g_span_head = head; g_span_gen = gen;
}
void nvn_gl_memory_written(uint64_t addr, uint64_t size) {
    static int check = -1;
    static LONG64 g_check_bad;
    int marked = 0;
    AcquireSRWLockExclusive(&g_span_lock);
    Tex *head = g_all_tex;
    LONG gen = g_tex_dead_gen;
    if (head != g_span_head || gen != g_span_gen) span_rebuild(head, gen);
    int lo = 0, hi = g_span_n;                         /* first span with lo >= addr + size */
    while (lo < hi) { int mid = (lo + hi) / 2; if (g_span[mid].lo < addr + size) lo = mid + 1; else hi = mid; }
    for (int i = lo - 1; i >= 0 && g_span[i].maxhi > addr; i--)
        if (g_span[i].hi > addr && !g_span[i].t->dead) { g_span[i].t->dirty = 1; marked++; }
    ReleaseSRWLockExclusive(&g_span_lock);
    if (check < 0) check = getenv("WT_TEXSPAN_CHECK") != NULL;
    if (check) {
        int want = 0;
        for (Tex *t = head; t; t = t->all_next)
            if (!t->dead && t->mem && t->storage && (uint64_t)(uintptr_t)t->mem < addr + size && addr < (uint64_t)(uintptr_t)t->mem + t->storage) want++;
        if (want != marked && InterlockedIncrement64(&g_check_bad) <= 10)
            printf("nvn_gl: TEXSPAN CHECK: flush %llx+%llx marked %d textures, the walk finds %d\n", (unsigned long long)addr, (unsigned long long)size, marked, want);
    }
}

/* [witchtime] NVN 55 entry points that B2's NVN 3.6.0 did not have. Each one logs its first calls (nvn55: ...).
 * Deferred binds take the same arguments as the plain ones; recorded the same way.
 * shortcut: a deferred bind is read when recorded, not when the command buffer runs; upgrade if a game rewrites the array
 * between recording and submit. */
#define NVN55_LOG() do { static int n_; logf_limited(&n_, 3, "nvn55: %s (x1 %llx x2 %llx x3 %llx)\n", hostfn_current_name(), (unsigned long long)A1, (unsigned long long)A2, (unsigned long long)A3); } while (0)
static void n55_nop(Ctx *c) { NVN55_LOG(); }
static void n55_true(Ctx *c) { NVN55_LOG(); RET(1); }
static void n55_zero(Ctx *c) { NVN55_LOG(); RET(0); }
static void n55_ubos(Ctx *c) { NVN55_LOG(); cmd_ubos(c); }
static void n55_ssbos(Ctx *c) { NVN55_LOG(); cmd_ssbos(c); }
static void n55_textures(Ctx *c) { NVN55_LOG(); cmd_textures(c); }
static void n55_images(Ctx *c) { NVN55_LOG(); cmd_images(c); }
/* Separate textures / samplers (handles: texture id | 1 << 32, sampler id << 20, nvn_c5.c). A separate texture handle is a
 * combined handle with sampler 0, so it is bound as one. shortcut: separate sampler binds are dropped (the shader translation
 * combines a texture with the sampler of its own handle); upgrade when a shader samples a separately bound sampler. */
static void n55_sep_texture(Ctx *c) { NVN55_LOG(); cmd_texture(c); }
static void n55_sep_textures(Ctx *c) { NVN55_LOG(); cmd_textures(c); }
/* Transform feedback, program subroutines, checkpoints, subtile size, ZF32 z-cull compression, virtual pool mapping: logged
 * no-ops. shortcut: transform feedback captures nothing and its draw draws nothing; upgrade when a pass that renders with it
 * is found missing. MapVirtual answers success without mapping (sparse pools are not modelled). */

static const struct { const char *name; ImportFn fn; } k_nvn[] = {
    {"nvnDeviceSetWindowOriginMode", dev_origin_mode}, {"nvnDeviceSetDepthMode", dev_depth_mode}, {"nvnDeviceGetTextureHandle", dev_texture_handle},
    {"nvnDeviceGetTexelFetchHandle", dev_texel_fetch_handle}, {"nvnDeviceGetImageHandle", dev_image_handle},
    {"nvnProgramInitialize", prog_initialize}, {"nvnProgramFinalize", prog_finalize}, {"nvnProgramSetShaders", prog_set_shaders}, {"nvnProgramSetShadersExt", prog_set_shaders},
    {"nvnSamplerBuilderSetDefaults", smpb_defaults}, {"nvnSamplerBuilderSetMinMagFilter", smpb_minmag}, {"nvnSamplerBuilderSetWrapMode", smpb_wrap},
    {"nvnSamplerBuilderSetLodClamp", smpb_lodclamp}, {"nvnSamplerBuilderSetLodBias", smpb_lodbias}, {"nvnSamplerBuilderSetCompare", smpb_compare},
    {"nvnSamplerBuilderSetMaxAnisotropy", smpb_aniso}, {"nvnSamplerBuilderSetReductionFilter", smpb_reduction},
    {"nvnSamplerInitialize", smp_initialize},     {"nvnSamplerPoolInitialize", spool_initialize}, {"nvnSamplerPoolRegisterSampler", spool_register}, {"nvnSamplerPoolRegisterSamplerBuilder", spool_register},
        {"nvnTextureBuilderSetDefaults", texb_defaults}, {"nvnTextureBuilderSetFlags", texb_flags}, {"nvnTextureBuilderSetTarget", texb_target},
    {"nvnTextureBuilderSetFormat", texb_format}, {"nvnTextureBuilderSetWidth", texb_width}, {"nvnTextureBuilderSetHeight", texb_height}, {"nvnTextureBuilderSetDepth", texb_depth},
    {"nvnTextureBuilderSetSize1D", texb_size1d}, {"nvnTextureBuilderSetSize2D", texb_size2d}, {"nvnTextureBuilderSetSize3D", texb_size3d}, {"nvnTextureBuilderSetLevels", texb_levels},
    {"nvnTextureBuilderSetSamples", texb_samples}, {"nvnTextureBuilderSetSwizzle", texb_swizzle}, {"nvnTextureBuilderSetDepthStencilMode", texb_dsmode},
    {"nvnTextureBuilderSetStorage", texb_storage}, {"nvnTextureBuilderSetPackagedTextureData", texb_packaged}, {"nvnTextureBuilderSetPackagedTextureLayout", texb_layout},
    {"nvnTextureBuilderSetStride", texb_stride}, {"nvnTextureBuilderGetStorageSize", texb_storage_size}, {"nvnTextureBuilderGetStorageAlignment", texb_storage_align},
    {"nvnTextureBuilderGetFlags", texb_get_flags}, {"nvnTextureBuilderGetTarget", texb_get_target}, {"nvnTextureBuilderGetFormat", texb_get_format},
    {"nvnTextureBuilderGetWidth", texb_get_width}, {"nvnTextureBuilderGetHeight", texb_get_height}, {"nvnTextureBuilderGetDepth", texb_get_depth},
    {"nvnTextureBuilderGetLevels", texb_get_levels}, {"nvnTextureBuilderGetSamples", texb_get_samples},
    {"nvnTextureInitialize", tex_initialize}, {"nvnTextureFinalize", tex_finalize}, {"nvnTextureGetFlags", tex_get_flags},
    {"nvnTextureGetTarget", tex_get_target}, {"nvnTextureGetFormat", tex_get_format}, {"nvnTextureGetWidth", tex_get_width}, {"nvnTextureGetHeight", tex_get_height},
    {"nvnTextureGetDepth", tex_get_depth}, {"nvnTextureGetLevels", tex_get_levels}, {"nvnTextureGetSamples", tex_get_samples}, {"nvnTextureGetStride", tex_get_stride},
    {"nvnTextureGetStorageSize", tex_get_storage_size}, {"nvnTextureGetMemoryOffset", tex_get_memory_offset}, {"nvnTextureGetTextureAddress", tex_get_address},
    {"nvnTextureBuilderGetStorageClass", texb_storage_class}, {"nvnTextureBuilderGetRawStorageClass", texb_raw_storage_class}, {"nvnTextureBuilderGetSparseTileLayout", texb_sparse_layout},
    {"nvnTextureGetStorageClass", tex_storage_class}, {"nvnTextureGetRawStorageClass", tex_raw_storage_class}, {"nvnTextureGetSparseTileLayout", tex_sparse_layout},
    {"nvnTextureGetDepthStencilMode", tex_get_dsmode},     {"nvnTextureWriteTexels", tex_write_texels}, {"nvnTextureWriteTexelsStrided", tex_write_texels}, {"nvnTextureFlushTexels", tex_flush_texels},
    {"nvnTextureViewSetDefaults", view_defaults}, {"nvnTextureViewSetLevels", view_levels}, {"nvnTextureViewSetLayers", view_layers}, {"nvnTextureViewSetFormat", view_format},
    {"nvnTextureViewSetSwizzle", view_swizzle}, {"nvnTextureViewSetDepthStencilMode", view_dsmode}, {"nvnTextureViewSetTarget", view_target},
    {"nvnTexturePoolInitialize", tpool_initialize}, {"nvnTexturePoolRegisterTexture", tpool_register},     {"nvnBlendStateSetBlendFunc", blend_func_set}, {"nvnBlendStateSetBlendEquation", blend_equation},
    {"nvnColorStateSetDefaults", color_defaults}, {"nvnColorStateSetBlendEnable", color_blend_enable}, {"nvnColorStateSetLogicOp", color_logic_op}, {"nvnColorStateSetAlphaTest", color_alpha_test},
    {"nvnChannelMaskStateSetDefaults", chanmask_defaults}, {"nvnChannelMaskStateSetChannelMask", chanmask_set},
                        {"nvnPolygonStateSetDefaults", poly_defaults}, {"nvnPolygonStateSetCullFace", poly_cull}, {"nvnPolygonStateSetFrontFace", poly_front}, {"nvnPolygonStateSetPolygonMode", poly_mode},
    {"nvnPolygonStateSetPolygonOffsetEnables", poly_offset}, {"nvnPolygonStateGetCullFace", poly_get_cull}, {"nvnPolygonStateGetFrontFace", poly_get_front},
    {"nvnPolygonStateGetPolygonMode", poly_get_mode}, {"nvnPolygonStateGetPolygonOffsetEnables", poly_get_offset},
    {"nvnDepthStencilStateSetDefaults", ds_defaults}, {"nvnDepthStencilStateSetDepthTestEnable", ds_depth_test}, {"nvnDepthStencilStateSetDepthWriteEnable", ds_depth_write},
    {"nvnDepthStencilStateSetDepthFunc", ds_depth_func}, {"nvnDepthStencilStateSetStencilTestEnable", ds_stencil_test}, {"nvnDepthStencilStateSetStencilFunc", ds_stencil_func},
    {"nvnDepthStencilStateSetStencilOp", ds_stencil_op}, {"nvnDepthStencilStateGetDepthTestEnable", ds_get_depth_test}, {"nvnDepthStencilStateGetDepthWriteEnable", ds_get_depth_write},
    {"nvnDepthStencilStateGetStencilTestEnable", ds_get_stencil_test}, {"nvnDepthStencilStateGetDepthFunc", ds_get_depth_func},
    {"nvnVertexAttribStateSetDefaults", vattr_defaults}, {"nvnVertexAttribStateSetFormat", vattr_format}, {"nvnVertexAttribStateSetStreamIndex", vattr_stream},
    {"nvnVertexStreamStateSetDefaults", vstream_defaults}, {"nvnVertexStreamStateSetStride", vstream_stride}, {"nvnVertexStreamStateSetDivisor", vstream_divisor},
    {"nvnCommandBufferInitialize", cmd_initialize}, {"nvnCommandBufferFinalize", cmd_finalize}, {"nvnCommandBufferAddCommandMemory", cmd_add_command_memory},
    {"nvnCommandBufferAddControlMemory", cmd_add_control_memory}, {"nvnCommandBufferGetCommandMemorySize", cmd_get_command_size}, {"nvnCommandBufferGetControlMemorySize", cmd_get_control_size},
        {"nvnCommandBufferIsRecording", cmd_is_recording},         {"nvnCommandBufferBeginRecording", cmd_begin}, {"nvnCommandBufferEndRecording", cmd_end}, {"nvnCommandBufferCallCommands", cmd_call}, {"nvnCommandBufferCopyCommands", cmd_call},
    {"nvnCommandBufferSetTexturePool", cmd_texpool}, {"nvnCommandBufferSetSamplerPool", cmd_smppool}, {"nvnCommandBufferBindProgram", cmd_program},
    {"nvnCommandBufferBindUniformBuffer", cmd_ubo}, {"nvnCommandBufferBindUniformBuffers", cmd_ubos}, {"nvnCommandBufferBindStorageBuffer", cmd_ssbo},
    {"nvnCommandBufferBindStorageBuffers", cmd_ssbos}, {"nvnCommandBufferBindTexture", cmd_texture}, {"nvnCommandBufferBindTextures", cmd_textures},
    {"nvnCommandBufferBindVertexBuffer", cmd_vbuf}, {"nvnCommandBufferBindVertexBuffers", cmd_vbufs}, {"nvnCommandBufferBindVertexAttribState", cmd_vattr},
    {"nvnCommandBufferBindVertexStreamState", cmd_vstream}, {"nvnCommandBufferBindBlendState", cmd_blend}, {"nvnCommandBufferBindColorState", cmd_color},
    {"nvnCommandBufferBindChannelMaskState", cmd_chanmask}, {"nvnCommandBufferBindMultisampleState", cmd_multisample}, {"nvnCommandBufferBindPolygonState", cmd_polygon},
    {"nvnCommandBufferBindDepthStencilState", cmd_depthstencil}, {"nvnCommandBufferSetViewport", cmd_viewport}, {"nvnCommandBufferSetViewports", cmd_viewports},
    {"nvnCommandBufferSetScissor", cmd_scissor}, {"nvnCommandBufferSetScissors", cmd_scissors}, {"nvnCommandBufferSetDepthRange", cmd_depth_range},
    {"nvnCommandBufferSetDepthRanges", cmd_depth_ranges}, {"nvnCommandBufferSetRenderTargets", cmd_targets}, {"nvnCommandBufferSetStencilRef", cmd_stencil_ref},
    {"nvnCommandBufferSetStencilValueMask", cmd_stencil_vmask}, {"nvnCommandBufferSetStencilMask", cmd_stencil_mask}, {"nvnCommandBufferSetBlendColor", cmd_blend_color},
    {"nvnCommandBufferSetAlphaRef", cmd_alpha_ref}, {"nvnCommandBufferSetPointSize", cmd_point_size}, {"nvnCommandBufferSetLineWidth", cmd_line_width},
    {"nvnCommandBufferSetPolygonOffsetClamp", cmd_poly_offset}, {"nvnCommandBufferSetRasterizerDiscard", cmd_rast_discard}, {"nvnCommandBufferSetDepthClamp", cmd_depth_clamp},
    {"nvnCommandBufferSetPrimitiveRestart", cmd_prim_restart}, {"nvnCommandBufferSetPatchSize", cmd_patch_size}, {"nvnCommandBufferClearColor", cmd_clear_color},
    {"nvnCommandBufferClearDepthStencil", cmd_clear_ds}, {"nvnCommandBufferDrawArrays", cmd_draw_arrays}, {"nvnCommandBufferDrawArraysInstanced", cmd_draw_arrays_inst},
    {"nvnCommandBufferDrawElements", cmd_draw_elements}, {"nvnCommandBufferDrawElementsBaseVertex", cmd_draw_elements_bv}, {"nvnCommandBufferDrawElementsInstanced", cmd_draw_elements_inst},
    {"nvnCommandBufferCopyBufferToTexture", cmd_copy_buf_tex}, {"nvnCommandBufferCopyTextureToTexture", cmd_copy_tex_tex}, {"nvnCommandBufferCopyTextureToBuffer", cmd_copy_tex_buf},
    {"nvnCommandBufferSetSampleMask", cmd_sample_mask}, {"nvnCommandBufferDownsample", cmd_downsample},
    {"nvnCommandBufferCopyBufferToBuffer", cmd_copy_buf_buf}, {"nvnCommandBufferUpdateUniformBuffer", cmd_update_ubo}, {"nvnCommandBufferClearBuffer", cmd_clear_buffer},
    {"nvnCommandBufferSetCopyRowStride", cmd_row_stride},
                {"nvnQueueSubmitCommands", queue_submit}, {"nvnQueuePresentTexture", queue_present},     {"nvnCommandBufferBindImages", cmd_images}, {"nvnCommandBufferBindImage", cmd_image}, {"nvnCommandBufferDispatchCompute", cmd_dispatch},
    {"nvnWindowBuilderSetTextures", wb_set_textures}, {"nvnWindowInitialize", win_initialize}, {"nvnWindowAcquireTexture", win_acquire}, {"nvnWindowSetCrop", win_set_crop},
    /* the rest of the API (see the block above the table) */
    {"nvnDeviceBuilderSetDefaults", devb_defaults}, {"nvnDeviceBuilderSetFlags", devb_set_flags}, {"nvnDeviceBuilderGetFlags", devb_get_flags}, {"nvnDeviceInitialize", dev_initialize},
    {"nvnDeviceFinalize", dev_finalize}, {"nvnDeviceGetWindowOriginMode", dev_get_origin_mode}, {"nvnDeviceGetDepthMode", dev_get_depth_mode},
    {"nvnDeviceGetCurrentTimestampInNanoseconds", dev_timestamp_now}, {"nvnDeviceGetTimestampInNanoseconds", dev_timestamp_of}, {"nvnDeviceGenerateDebugDomainId", dev_debug_domain},
    {"nvnDeviceGetSeparateTextureHandle", dev_separate_handle}, {"nvnDeviceGetSeparateSamplerHandle", dev_separate_sampler_handle}, {"nvnDeviceIsExternalDebuggerAttached", dev_debugger_attached},
    {"nvnDeviceInstallDebugCallback", n_nop}, {"nvnDeviceApplyDeferredFinalizes", dev_apply_deferred}, {"nvnDeviceSetDebugLabel", any_set_label},
    {"nvnDeviceFinalizeCommandHandle", dev_finalize_command_handle}, {"nvnQueueBuilderSetDevice", any_set_device}, {"nvnQueueBuilderGetDevice", any_get_device},
    {"nvnWindowBuilderSetDevice", any_set_device}, {"nvnWindowBuilderGetDevice", any_get_device}, {"nvnTextureBuilderSetDevice", any_set_device},
    {"nvnTextureBuilderGetDevice", any_get_device}, {"nvnSamplerBuilderSetDevice", any_set_device}, {"nvnSamplerBuilderGetDevice", any_get_device}, {"nvnSyncInitialize", sync_initialize},
    {"nvnSyncFinalize", sync_finalize}, {"nvnSyncSetDebugLabel", any_set_label}, {"nvnSyncWait", sync_wait}, {"nvnQueueFenceSync", queue_fence_sync}, {"nvnQueueWaitSync", queue_wait_sync},
    {"nvnSyncCreateGLSync", sync_no_gl_interop}, {"nvnSyncInitializeFromFencedGLSync", sync_no_gl_interop}, {"nvnEventBuilderSetDefaults", evb_defaults},
    {"nvnEventBuilderSetStorage", evb_storage}, {"nvnEventBuilderGetStorage", evb_get_storage}, {"nvnEventBuilderGetMemoryPool", ev_get_pool},
    {"nvnEventBuilderGetMemoryOffset", ev_get_offset}, {"nvnEventInitialize", ev_initialize}, {"nvnEventFinalize", ev_finalize}, {"nvnEventGetValue", ev_get_value},
    {"nvnEventSignal", ev_signal}, {"nvnEventGetMemoryPool", ev_get_pool}, {"nvnEventGetMemoryOffset", ev_get_offset}, {"nvnQueueBuilderSetDefaults", qb_defaults},
    {"nvnQueueBuilderSetFlags", qb_set_flags}, {"nvnQueueBuilderSetCommandMemorySize", qb_set_cmd}, {"nvnQueueBuilderSetComputeMemorySize", qb_set_compute},
    {"nvnQueueBuilderSetControlMemorySize", qb_set_control}, {"nvnQueueBuilderSetCommandFlushThreshold", qb_set_threshold}, {"nvnQueueBuilderSetQueuePriority", qb_set_priority},
    {"nvnQueueBuilderSetQueueMemory", qb_set_memory}, {"nvnQueueBuilderGetFlags", qb_get_flags}, {"nvnQueueBuilderGetCommandMemorySize", qb_get_cmd},
    {"nvnQueueBuilderGetComputeMemorySize", qb_get_compute}, {"nvnQueueBuilderGetControlMemorySize", qb_get_control}, {"nvnQueueBuilderGetCommandFlushThreshold", qb_get_threshold},
    {"nvnQueueBuilderGetQueuePriority", qb_get_priority}, {"nvnQueueBuilderGetMemory", qb_get_memory}, {"nvnQueueBuilderGetMemorySize", qb_get_memory_size},
    {"nvnQueueBuilderGetQueueMemorySize", qb_get_queue_memory_size}, {"nvnQueueInitialize", queue_initialize}, {"nvnQueueFinalize", queue_finalize}, {"nvnQueueSetDebugLabel", any_set_label},
    {"nvnQueueGetTotalCommandMemoryUsed", queue_total_cmd}, {"nvnQueueGetTotalControlMemoryUsed", queue_total_control}, {"nvnQueueGetTotalComputeMemoryUsed", queue_total_compute},
    {"nvnQueueResetMemoryUsageCounts", queue_reset_usage}, {"nvnQueueFlush", queue_flush}, {"nvnQueueFinish", queue_finish}, {"nvnQueueGetError", queue_get_error},
    {"nvnQueueAcquireTexture", queue_acquire}, {"nvnMultisampleStateSetDefaults", ms_defaults}, {"nvnMultisampleStateSetMultisampleEnable", ms_enable},
    {"nvnMultisampleStateSetAlphaToCoverageEnable", ms_a2c}, {"nvnMultisampleStateSetAlphaToCoverageDither", ms_a2c_dither}, {"nvnMultisampleStateSetSamples", ms_samples},
    {"nvnMultisampleStateSetRasterSamples", ms_raster_samples}, {"nvnMultisampleStateSetCoverageToColorEnable", ms_c2c}, {"nvnMultisampleStateSetCoverageToColorOutput", ms_c2c_output},
    {"nvnMultisampleStateSetCoverageModulationMode", ms_covmod}, {"nvnMultisampleStateSetSampleLocationsEnable", ms_locations_on},
    {"nvnMultisampleStateSetSampleLocationsGridEnable", ms_grid_on}, {"nvnMultisampleStateSetSampleLocations", ms_set_locations}, {"nvnMultisampleStateGetMultisampleEnable", ms_get_enable},
    {"nvnMultisampleStateGetAlphaToCoverageEnable", ms_get_a2c}, {"nvnMultisampleStateGetAlphaToCoverageDither", ms_get_a2c_dither}, {"nvnMultisampleStateGetSamples", ms_get_samples},
    {"nvnMultisampleStateGetRasterSamples", ms_get_raster_samples}, {"nvnMultisampleStateGetCoverageToColorEnable", ms_get_c2c},
    {"nvnMultisampleStateGetCoverageToColorOutput", ms_get_c2c_output}, {"nvnMultisampleStateGetCoverageModulationMode", ms_get_covmod},
    {"nvnMultisampleStateGetSampleLocationsEnable", ms_get_locations_on}, {"nvnMultisampleStateGetSampleLocationsGridEnable", ms_get_grid_on},
    {"nvnMultisampleStateGetSampleLocationsGrid", ms_get_grid}, {"nvnBlendStateSetDefaults", blend_defaults}, {"nvnBlendStateSetBlendTarget", blend_target},
    {"nvnBlendStateSetAdvancedMode", blend_adv_mode}, {"nvnBlendStateSetAdvancedOverlap", blend_adv_overlap}, {"nvnBlendStateSetAdvancedPremultipliedSrc", blend_adv_premult},
    {"nvnBlendStateSetAdvancedNormalizedDst", blend_adv_normdst}, {"nvnBlendStateGetBlendTarget", blend_get_target}, {"nvnBlendStateGetBlendFunc", blend_get_func},
    {"nvnBlendStateGetBlendEquation", blend_get_equation}, {"nvnBlendStateGetAdvancedMode", blend_get_adv_mode}, {"nvnBlendStateGetAdvancedOverlap", blend_get_adv_overlap},
    {"nvnBlendStateGetAdvancedPremultipliedSrc", blend_get_adv_premult}, {"nvnBlendStateGetAdvancedNormalizedDst", blend_get_adv_normdst},
    {"nvnColorStateGetBlendEnable", color_get_blend_enable}, {"nvnColorStateGetLogicOp", color_get_logic_op}, {"nvnColorStateGetAlphaTest", color_get_alpha_test},
    {"nvnChannelMaskStateGetChannelMask", chanmask_get}, {"nvnDepthStencilStateGetStencilFunc", ds_get_stencil_func}, {"nvnDepthStencilStateGetStencilOp", ds_get_stencil_op},
    {"nvnVertexAttribStateGetFormat", vattr_get_format}, {"nvnVertexAttribStateGetStreamIndex", vattr_get_stream}, {"nvnVertexStreamStateGetStride", vstream_get_stride},
    {"nvnVertexStreamStateGetDivisor", vstream_get_divisor}, {"nvnSamplerBuilderSetBorderColor", smpb_border_f}, {"nvnSamplerBuilderSetBorderColori", smpb_border_i},
    {"nvnSamplerBuilderSetBorderColorui", smpb_border_i}, {"nvnSamplerBuilderSetLodSnap", smpb_lod_snap}, {"nvnSamplerBuilderGetMinMagFilter", smp_get_minmag},
    {"nvnSamplerBuilderGetWrapMode", smp_get_wrap}, {"nvnSamplerBuilderGetLodClamp", smp_get_lodclamp}, {"nvnSamplerBuilderGetLodBias", smp_get_lodbias},
    {"nvnSamplerBuilderGetCompare", smp_get_compare}, {"nvnSamplerBuilderGetBorderColor", smp_get_border}, {"nvnSamplerBuilderGetBorderColori", smp_get_border},
    {"nvnSamplerBuilderGetBorderColorui", smp_get_border}, {"nvnSamplerBuilderGetMaxAnisotropy", smp_get_aniso}, {"nvnSamplerBuilderGetReductionFilter", smp_get_reduction},
    {"nvnSamplerBuilderGetLodSnap", smp_get_lod_snap}, {"nvnSamplerGetMinMagFilter", smp_get_minmag}, {"nvnSamplerGetWrapMode", smp_get_wrap}, {"nvnSamplerGetLodClamp", smp_get_lodclamp},
    {"nvnSamplerGetLodBias", smp_get_lodbias}, {"nvnSamplerGetCompare", smp_get_compare}, {"nvnSamplerGetBorderColor", smp_get_border}, {"nvnSamplerGetBorderColori", smp_get_border},
    {"nvnSamplerGetBorderColorui", smp_get_border}, {"nvnSamplerGetMaxAnisotropy", smp_get_aniso}, {"nvnSamplerGetReductionFilter", smp_get_reduction}, {"nvnSamplerCompare", smp_compare},
    {"nvnSamplerGetDebugID", any_debug_id}, {"nvnSamplerFinalize", smp_finalize}, {"nvnSamplerSetDebugLabel", any_set_label}, {"nvnSamplerPoolFinalize", spool_finalize},
    {"nvnSamplerPoolGetMemoryPool", spool_get_pool}, {"nvnSamplerPoolGetMemoryOffset", spool_get_offset}, {"nvnSamplerPoolGetSize", spool_get_size},
    {"nvnSamplerPoolSetDebugLabel", any_set_label}, {"nvnTextureBuilderGetSwizzle", texb_get_swizzle}, {"nvnTextureBuilderGetDepthStencilMode", texb_get_dsmode},
    {"nvnTextureBuilderGetMemoryPool", texb_get_pool}, {"nvnTextureBuilderGetMemoryOffset", texb_get_offset}, {"nvnTextureBuilderGetPackagedTextureData", texb_get_packaged},
    {"nvnTextureBuilderGetPackagedTextureLayout", texb_get_layout}, {"nvnTextureBuilderGetStride", texb_get_stride}, {"nvnTextureBuilderSetGLTextureName", texb_set_glname},
    {"nvnTextureBuilderGetGLTextureName", texb_get_glname}, {"nvnTextureGetSwizzle", tex_get_swizzle}, {"nvnTextureGetMemoryPool", tex_get_pool}, {"nvnTextureCompare", tex_compare},
    {"nvnTextureGetDebugID", any_debug_id}, {"nvnTextureGetViewOffset", tex_view_offset}, {"nvnTextureReadTexels", tex_read_texels}, {"nvnTextureReadTexelsStrided", tex_read_texels},
    {"nvnTextureInvalidateTexels", tex_invalidate_texels}, {"nvnTextureSetDebugLabel", any_set_label}, {"nvnTextureViewGetLevels", view_get_levels},
    {"nvnTextureViewGetLayers", view_get_layers}, {"nvnTextureViewGetFormat", view_get_format}, {"nvnTextureViewGetSwizzle", view_get_swizzle},
    {"nvnTextureViewGetDepthStencilMode", view_get_dsmode}, {"nvnTextureViewGetTarget", view_get_target}, {"nvnTextureViewCompare", view_compare}, {"nvnTexturePoolFinalize", tpool_finalize},
    {"nvnTexturePoolGetMemoryPool", tpool_get_pool}, {"nvnTexturePoolGetMemoryOffset", tpool_get_offset}, {"nvnTexturePoolGetSize", tpool_get_size},
    {"nvnTexturePoolRegisterImage", tpool_register}, {"nvnTexturePoolSetDebugLabel", any_set_label}, {"nvnProgramSetDebugLabel", any_set_label},
    {"nvnProgramSetSampleShading", prog_sample_shading}, {"nvnWindowBuilderSetDefaults", wb_defaults}, {"nvnWindowBuilderSetNativeWindow", wb_native},
    {"nvnWindowBuilderSetPresentInterval", wb_interval}, {"nvnWindowBuilderSetNumActiveTextures", wb_num_active}, {"nvnWindowBuilderGetNativeWindow", wb_get_native},
    {"nvnWindowBuilderGetPresentInterval", wb_get_interval}, {"nvnWindowBuilderGetNumTextures", wb_get_num_textures}, {"nvnWindowBuilderGetNumActiveTextures", wb_get_num_active},
    {"nvnWindowBuilderGetTexture", wb_get_texture}, {"nvnWindowFinalize", win_finalize}, {"nvnWindowSetDebugLabel", any_set_label}, {"nvnWindowSetPresentInterval", win_set_interval},
    {"nvnWindowGetPresentInterval", win_get_interval}, {"nvnWindowGetNativeWindow", win_get_native}, {"nvnWindowGetNumTextures", win_get_num_textures},
    {"nvnWindowGetNumActiveTextures", win_get_num_active}, {"nvnWindowSetNumActiveTextures", win_set_num_active}, {"nvnWindowGetCrop", win_get_crop},
    {"nvnCommandBufferSetMemoryCallback", cmd_set_callback}, {"nvnCommandBufferSetMemoryCallbackData", cmd_set_callback_data}, {"nvnCommandBufferGetMemoryCallback", cmd_get_callback},
    {"nvnCommandBufferGetMemoryCallbackData", cmd_get_callback_data}, {"nvnCommandBufferSetCommandMemoryCallbackEnabled", cmd_callback_enabled},
    {"nvnCommandBufferGetCommandMemoryUsed", cmd_get_command_used}, {"nvnCommandBufferGetControlMemoryUsed", cmd_get_control_used},
    {"nvnCommandBufferGetCommandMemoryFree", cmd_get_command_free}, {"nvnCommandBufferGetControlMemoryFree", cmd_get_control_free}, {"nvnCommandBufferGetCopyRowStride", cmd_get_row_stride},
    {"nvnCommandBufferGetCopyImageStride", cmd_get_image_stride}, {"nvnCommandBufferSetCopyImageStride", cmd_image_stride}, {"nvnCommandBufferSetDepthBounds", cmd_depth_bounds},
    {"nvnCommandBufferSetConservativeRasterEnable", cmd_cons_raster}, {"nvnCommandBufferSetConservativeRasterDilate", cmd_cons_dilate},
    {"nvnCommandBufferSetSubpixelPrecisionBias", cmd_subpixel_bias}, {"nvnCommandBufferSetViewportSwizzles", cmd_viewport_swizzles},
    {"nvnCommandBufferSetInnerTessellationLevels", cmd_tess_levels}, {"nvnCommandBufferSetOuterTessellationLevels", cmd_tess_levels}, {"nvnCommandBufferBarrier", cmd_barrier},
    {"nvnCommandBufferDiscardColor", cmd_discard_color}, {"nvnCommandBufferDiscardDepthStencil", cmd_discard_ds}, {"nvnCommandBufferClearColori", cmd_clear_color_typed},
    {"nvnCommandBufferClearColorui", cmd_clear_color_typed}, {"nvnCommandBufferClearTexture", cmd_clear_texture}, {"nvnCommandBufferClearTexturei", cmd_clear_texture},
    {"nvnCommandBufferClearTextureui", cmd_clear_texture}, {"nvnCommandBufferDownsampleTextureView", cmd_downsample_view}, {"nvnCommandBufferTiledDownsample", cmd_downsample},
    {"nvnCommandBufferTiledDownsampleTextureView", cmd_downsample_view}, {"nvnCommandBufferDrawArraysIndirect", cmd_draw_arrays_indirect},
    {"nvnCommandBufferDrawElementsIndirect", cmd_draw_elements_indirect}, {"nvnCommandBufferMultiDrawArraysIndirectCount", cmd_multi_draw_arrays_indirect},
    {"nvnCommandBufferMultiDrawElementsIndirectCount", cmd_multi_draw_elements_indirect}, {"nvnCommandBufferDispatchComputeIndirect", cmd_dispatch_indirect},
    {"nvnCommandBufferSetRenderEnable", cmd_render_enable}, {"nvnCommandBufferSetRenderEnableConditional", cmd_render_enable_cond}, {"nvnCommandBufferResetCounter", cmd_reset_counter},
    {"nvnCommandBufferReportCounter", cmd_report_counter}, {"nvnCommandBufferReportValue", cmd_report_value}, {"nvnCommandBufferFenceSync", cmd_fence_sync},
    {"nvnCommandBufferWaitSync", cmd_wait_sync}, {"nvnCommandBufferSignalEvent", cmd_signal_event}, {"nvnCommandBufferWaitEvent", cmd_wait_event},
    {"nvnCommandBufferDrawTexture", cmd_draw_texture},
    {"nvnCommandBufferBindCoverageModulationTable", cmd_covmod_table},{"nvnCommandBufferPushDebugGroup", cmd_push_group}, {"nvnCommandBufferPushDebugGroupStatic", cmd_push_group},
    {"nvnCommandBufferPushDebugGroupDynamic", cmd_push_group}, {"nvnCommandBufferPopDebugGroup", cmd_pop_group}, {"nvnCommandBufferPopDebugGroupId", cmd_pop_group},
    {"nvnCommandBufferInsertDebugMarker", cmd_marker}, {"nvnCommandBufferInsertDebugMarkerStatic", cmd_marker_id}, {"nvnCommandBufferInsertDebugMarkerDynamic", cmd_marker_id},
    {"nvnCommandBufferSetDebugLabel", cmd_set_label},
    /* no effect on this platform by the meaning of the call itself: each one is explained in nvn_audit_notes.tsv */
    {"nvnCommandBufferSetShaderScratchMemory", n_nop}, {"nvnSetExternalDebuggerEnabledNVX", n_nop}, {"nvnDeviceSetIntermediateShaderCache", n_nop}, {"nvnDeviceWalkDebugDatabase", n_nop},
    {"nvnCommandBufferSetTiledCacheAction", n_nop}, {"nvnCommandBufferSetTiledCacheTileSize", n_nop}, {"nvnCommandBufferSaveZCullData", n_nop},
    {"nvnCommandBufferRestoreZCullData", n_nop}, {"nvnCommandBufferSetStencilCullCriteria", n_nop}, {"nvnCommandBufferResolveDepthBuffer", n_nop},
    {"nvnCommandBufferSetColorReductionEnable", n_nop}, {"nvnCommandBufferSetColorReductionThresholds", n_nop}, {"nvnBufferInvalidateMappedRange", n_nop},
    {"nvnMemoryPoolInvalidateMappedRange", n_nop}, {"nvnDeviceRegisterFastClearColor", n_true}, {"nvnDeviceRegisterFastClearColori", n_true},
    {"nvnDeviceRegisterFastClearColorui", n_true}, {"nvnDeviceRegisterFastClearDepth", n_true}, {"nvnTextureBuilderGetZCullStorageSize", n_zero},
    {"nvnTextureGetZCullStorageSize", n_zero},
    /* [witchtime] NVN 55 (see above) */
    {"nvnTextureBuilderGetViewOffset", texb_view_offset},
    {"nvnCommandBufferBindUniformBuffersDeferred", n55_ubos}, {"nvnCommandBufferBindStorageBuffersDeferred", n55_ssbos},
    {"nvnCommandBufferBindTexturesDeferred", n55_textures}, {"nvnCommandBufferBindImagesDeferred", n55_images},
    {"nvnCommandBufferBindSeparateTexture", n55_sep_texture}, {"nvnCommandBufferBindSeparateTextures", n55_sep_textures},
    {"nvnCommandBufferBindSeparateTexturesDeferred", n55_sep_textures}, {"nvnCommandBufferBindSeparateSampler", n55_nop},
    {"nvnCommandBufferBindSeparateSamplers", n55_nop}, {"nvnCommandBufferBindSeparateSamplersDeferred", n55_nop},
    {"nvnCommandBufferBindTransformFeedbackBuffer", n55_nop}, {"nvnCommandBufferBindTransformFeedbackBuffers", n55_nop},
    {"nvnCommandBufferBeginTransformFeedback", n55_nop}, {"nvnCommandBufferEndTransformFeedback", n55_nop},
    {"nvnCommandBufferPauseTransformFeedback", n55_nop}, {"nvnCommandBufferResumeTransformFeedback", n55_nop},
    {"nvnCommandBufferDrawTransformFeedback", n55_nop},
    {"nvnProgramSetSubroutineLinkage", n55_true}, {"nvnCommandBufferSetProgramSubroutines", n55_nop},
    {"nvnProgramGetSubtileSize", n55_zero}, {"nvnCommandBufferOverrideSubtileSize", n55_nop},
    {"nvnCommandBufferInsertCheckpointStatic", n55_nop}, {"nvnCommandBufferInsertCheckpointDynamic", n55_nop},
    {"nvnDeviceSetAutomaticCheckpointsEnable", n55_nop}, {"nvnDeviceSetAutomaticCheckpointsMask", n55_nop},
    {"nvnDeviceSetAutomaticCheckpointsSamplingInterval", n55_nop}, {"nvnDeviceSetAutomaticCheckpointsByDebugGroup", n55_nop},
    {"nvnDeviceSetCheckpointCallStacksEnable", n55_nop}, {"nvnDeviceSetCheckpointMaxCallStacksDepth", n55_nop},
    {"nvnCommandBufferSetZCullZF32CompressionEnable", n55_nop}, {"nvnMemoryPoolMapVirtual", n55_true},
};

/* The host function for an NVN entry point, or NULL when this backend does not implement it. */
ImportFn nvn_gl_pick(const char *name) {
    for (size_t i = 0; i < sizeof k_nvn / sizeof k_nvn[0]; i++) if (strcmp(name, k_nvn[i].name) == 0) return k_nvn[i].fn;
    return NULL;
}
