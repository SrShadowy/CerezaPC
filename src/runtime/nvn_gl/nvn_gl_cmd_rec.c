/*
 * CerezaPC NVN OpenGL Backend — Command List Recording
 * Linux First: Pure POSIX / C11, zero <windows.h> leakage.
 * Budget: <= 450 lines.
 */

/* ---------------------------------------------------------------- command lists */
/* the OP_* list: nvn_front.h */
static const char *const k_op_name[OP_COUNT] = {
    "nop", "SetTexturePool", "SetSamplerPool", "BindProgram", "BindUniformBuffer", "BindStorageBuffer", "BindTexture", "BindVertexBuffer", "BindVertexAttribState",
    "BindVertexStreamState", "BindBlendState", "BindColorState", "BindChannelMaskState", "BindMultisampleState", "BindPolygonState", "BindDepthStencilState",
    "SetViewports", "SetScissors", "SetDepthRanges", "SetRenderTargets", "SetStencilRef", "SetStencilValueMask", "SetStencilMask", "SetBlendColor", "SetAlphaRef",
    "SetPointSize", "SetLineWidth", "SetPolygonOffsetClamp", "SetSampleMask", "SetRasterizerDiscard", "SetDepthClamp", "SetPrimitiveRestart", "SetPatchSize",
    "ClearColor", "ClearDepthStencil", "DrawArrays", "DrawElements", "CopyBufferToTexture", "CopyTextureToTexture", "Downsample", "CopyBufferToBuffer",
    "UpdateUniformBuffer", "ClearBuffer", "CallCommands", "SetCopyRowStride", "CopyTextureToBuffer", "DispatchCompute", "BindImage", "SetCopyImageStride", "SetDepthBounds", "SetConservativeRasterEnable", "SetConservativeRasterDilate",
    "SetSubpixelPrecisionBias", "SetViewportSwizzles", "SetTessellationLevels", "Barrier", "Discard", "ClearTexture", "DownsampleTextureView", "DrawIndirect",
    "DispatchComputeIndirect", "SetRenderEnable", "ResetCounter", "ReportCounter", "ReportValue", "FenceSync", "WaitSync", "SignalEvent", "WaitEvent",
    "BindCoverageModulationTable", "DebugGroup", "DrawTexture"};

typedef struct { uint8_t *data; size_t len; uint32_t gen, model_cmd, model_ctrl, dispatches; int finalized; LONG64 created, used; } List;
static List *g_lists;
static int g_list_count, g_list_cap, *g_list_free, g_list_free_n;
static SRWLOCK g_list_lock = SRWLOCK_INIT;

static CmdBuf *cb_new(uint64_t g) { return hnew(g, K_CMD, sizeof(CmdBuf)); }
static CmdBuf *cb_get(uint64_t g) {
    CmdBuf *cb = hobj(g, K_CMD);
    return cb ? cb : cb_new(g);
}
/* Appends a command with x1..x7 as its arguments and room for `blob` more bytes; returns it (valid until the next append). */
static Cmd *rec(Ctx *c, uint32_t op, size_t blob) {
    CmdBuf *cb = cb_get(A0);
    size_t need = sizeof(Cmd) + ((blob + 7) & ~(size_t)7);
    if (cb->len + need > cb->cap) { cb->cap = (cb->cap + need) * 2 + 4096; cb->data = realloc(cb->data, cb->cap); }
    {   /* Command memory as the game sees it. The real encoding is the driver's own; the model is 8 bytes per command plus its
         * array payload (control memory: 32 bytes per recording, charged by EndRecording). When the memory the game added is
         * used up, its callback is asked for more, as NVN does (NVN_COMMAND_BUFFER_MEMORY_EVENT_OUT_OF_COMMAND_MEMORY = 0). */
        uint64_t use = 8 + ((blob + 7) & ~(size_t)7);
        if (cb->cmd_size && cb->cmd_used + use > cb->cmd_size && cb->callback && !cb->callback_off && !cb->in_callback) {
            uint64_t sx[19];
            V128 sv[8];
            memcpy(sx, c->x, sizeof sx); memcpy(sv, c->v, sizeof sv);
            cb->in_callback = 1;
            c->x[1] = 0; c->x[2] = (use + 0xff) & ~0xffull; c->x[3] = cb->callback_data;
            call_guest(c, cb->callback);
            cb->in_callback = 0;
            memcpy(c->x, sx, sizeof sx); memcpy(c->v, sv, sizeof sv);
            if (cb->len + need > cb->cap) { cb->cap = (cb->cap + need) * 2 + 4096; cb->data = realloc(cb->data, cb->cap); }
        }
        cb->cmd_used += use; cb->rec_cmd += use;
    }
    Cmd *m = (Cmd *)(cb->data + cb->len);
    cb->len += need;
    m->op = op; m->size = (uint32_t)need;
    for (int i = 0; i < 7; i++) m->a[i] = c->x[i + 1];
    return m;
}

static uint64_t list_register(uint8_t *data, size_t len, uint32_t model_cmd, uint32_t model_ctrl, uint32_t dispatches) {
    AcquireSRWLockExclusive(&g_list_lock);
    int i;
    if (g_list_free_n) i = g_list_free[--g_list_free_n];
    else {
        if (g_list_count == g_list_cap) {
            g_list_cap = g_list_cap ? g_list_cap * 2 : 1024;
            g_lists = realloc(g_lists, sizeof *g_lists * (size_t)g_list_cap);
            g_list_free = realloc(g_list_free, sizeof *g_list_free * (size_t)g_list_cap);
            memset(g_lists + g_list_count, 0, sizeof *g_lists * (size_t)(g_list_cap - g_list_count));
        }
        i = g_list_count++;
    }
    g_lists[i].data = data; g_lists[i].len = len; g_lists[i].created = g_st.frames; g_lists[i].used = -1;
    g_lists[i].model_cmd = model_cmd; g_lists[i].model_ctrl = model_ctrl; g_lists[i].dispatches = dispatches; g_lists[i].finalized = 0;
    uint64_t h = ((uint64_t)(g_lists[i].gen & 0x7fffffff) << 32) | (uint32_t)(i + 1);
    ReleaseSRWLockExclusive(&g_list_lock);
    InterlockedIncrement64(&g_st.lists);
    return h;
}
static uint8_t *list_lookup(uint64_t h, size_t *len) {
    uint8_t *data = NULL;
    uint32_t i = (uint32_t)h - 1;
    AcquireSRWLockShared(&g_list_lock);
    if (h && i < (uint32_t)g_list_count && g_lists[i].data && (g_lists[i].gen & 0x7fffffff) == (uint32_t)(h >> 32)) { data = g_lists[i].data; *len = g_lists[i].len; g_lists[i].used = g_st.frames; }
    ReleaseSRWLockShared(&g_list_lock);
    return data;
}
/* Render thread, once per frame: drop lists not submitted for a while (NVN has no call that frees a command handle). */
static void list_collect(void) {
    AcquireSRWLockExclusive(&g_list_lock);
    for (int i = 0; i < g_list_count; i++) {
        List *l = &g_lists[i];
        if (!l->data) continue;
        LONG64 last = l->used >= 0 ? l->used : l->created;
        if (l->finalized || g_st.frames - last > 120) { free(l->data); l->data = NULL; l->gen++; g_list_free[g_list_free_n++] = i; }      /* finalized by the game, or (a handle the game never finalized) unused for two seconds */
    }
    ReleaseSRWLockExclusive(&g_list_lock);
}

